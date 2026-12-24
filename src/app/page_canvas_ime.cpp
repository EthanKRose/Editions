// The part of PageCanvas that works with input methods: dead keys, accent menus, Japanese, Chinese and the
// like. Text being composed is shown in a copy of the document and never given to the editor (SPEC 10).
#include "app/page_canvas.h"
#include "app/selection_ends.h"
#include "core/text/legal_text.h"

#include <QBrush>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScopeGuard>
#include <QTextCharFormat>
#include <QTextFormat>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr std::size_t textAround = 1024; // on each side of the caret, for the input method

const Leaf* findLeaf(const Leaves& leaves, BlockId block) {
    const auto found = std::ranges::find(leaves.all, block, &Leaf::id);
    return found == leaves.all.end() || !found->paragraph ? nullptr : &*found;
}

// What an input method may know of the paragraph with the caret, without composed text. The places count from
// the start of `text`.
struct Surroundings {
    std::u16string text;
    std::size_t caret = 0, anchor = 0;
    std::size_t begin = 0; // of the text in the paragraph
};

// `length` units from the caret on are being composed.
Surroundings surroundingsOf(std::u16string_view paragraph, std::size_t caret, std::size_t anchor,
                            std::size_t length) {
    std::u16string_view before = paragraph.substr(0, caret), after = paragraph.substr(caret + length);
    std::size_t cut = before.size() - std::min(before.size(), textAround);
    if (insideSurrogatePair(before, cut))
        ++cut;
    before.remove_prefix(cut);
    std::size_t end = std::min(after.size(), textAround);
    if (insideSurrogatePair(after, end))
        --end;
    after = after.substr(0, end);
    Surroundings result{std::u16string(before), before.size(), 0, cut};
    result.text += after;
    result.anchor = std::min(anchor - std::min(anchor, cut), result.text.size());
    return result;
}

} // namespace

// ---- Events ----

void PageCanvas::inputMethodEvent(QInputMethodEvent* event) {
    event->accept();
    // Without the focus, the text was committed already, but some platforms send it again.
    if (isResetting_ || !hasFocus())
        return;
    std::optional<TextRange> replaced = composition_ ? composition_->replaced : std::nullopt;
    if (event->replacementStart() != 0 || event->replacementLength() > 0)
        replaced = rangeOf(*event);
    const bool isComposed = !event->preeditString().isEmpty();
    if (!event->commitString().isEmpty() || (event->replacementLength() > 0 && !isComposed)) {
        commit(event->commitString(), replaced);
        replaced.reset();
    }
    for (const QInputMethodEvent::Attribute& each : event->attributes())
        if (each.type == QInputMethodEvent::Selection) {
            dropComposition();
            replaced.reset();
            selectAround(each.start, each.length);
        }
    if (isComposed)
        compose(*event, replaced);
    else
        dropComposition();
}

// Windows does this before it sends other text for a word. The places count in Qt::ImSurroundingText.
void PageCanvas::selectAround(std::int64_t start, std::int64_t length) {
    const Position head = session_.editor().selection().head;
    const Leaves leaves = leavesAround(session_.editor().document(), head.block);
    const Leaf* leaf = findLeaf(leaves, head.block);
    if (!leaf)
        return;
    const std::u16string& text = (*leaf->paragraph)->text;
    const auto begin = static_cast<std::int64_t>(surroundingsOf(text, head.offset, head.offset, 0).begin);
    const auto place = [&](std::int64_t offset) {
        const auto last = static_cast<std::int64_t>(text.size());
        return Position{head.block, static_cast<std::uint32_t>(std::clamp<std::int64_t>(offset, 0, last))};
    };
    select(place(begin + start), {place(begin + start + length), Affinity::Before});
}

// Counts from the caret, or from where the selection was, which goes first (QInputMethodEvent). While text is
// composed, that is where this is, in the place of what it replaces.
// shortcut: a range beside that is joined with it, together with what is between; no platform asks for that.
TextRange PageCanvas::rangeOf(const QInputMethodEvent& event) const {
    const Selection& selection = session_.editor().selection();
    const Leaves leaves = leavesAround(session_.editor().document(), selection.head.block);
    auto [from, to] = endsOf(leaves, selection);
    std::int64_t first = event.replacementStart(), last = first + event.replacementLength();
    if (composition_) {
        if (const auto& old = composition_->replaced)
            std::tie(from, to) = std::pair(old->from, old->to);
        first = std::min<std::int64_t>(first, 0);
        last = std::max<std::int64_t>(last, 0);
    } else if (last < 0) { // beside the selection
        to = from;
    } else if (first > 0) {
        from = to;
    }
    const auto moved = [&leaves](Position place, std::int64_t by) {
        const Leaf* leaf = findLeaf(leaves, place.block);
        const auto length = leaf ? static_cast<std::int64_t>((*leaf->paragraph)->text.size()) : 0;
        place.offset =
            static_cast<std::uint32_t>(std::clamp<std::int64_t>(std::int64_t{place.offset} + by, 0, length));
        return place;
    };
    return {moved(from, first), moved(to, last)};
}

void PageCanvas::commit(const QString& text, std::optional<TextRange> replaced) {
    const bool wasComposing = isComposing();
    dropComposition();
    const std::u16string committed = text.toStdU16String();
    run(
        [&](const EditContext& context) {
            Transaction result = insertComposed(context, committed, replaced);
            if (wasComposing)
                result.coalesce = CoalesceKey::None; // an undo step of its own
            return result;
        },
        Affinity::Before);
}

void PageCanvas::compose(const QInputMethodEvent& event, std::optional<TextRange> replaced) {
    // Of the same length as in the event, because the attributes count in that.
    std::u16string text = legalText(event.preeditString().toStdU16String());
    std::ranges::replace(text, u'\uFFFD', u' ');
    Composition next;
    next.text = event.preeditString();
    next.replaced = replaced;
    const auto length = static_cast<int>(text.size());
    next.caret = static_cast<std::uint32_t>(length);
    for (const QInputMethodEvent::Attribute& each : event.attributes()) {
        if (each.type == QInputMethodEvent::Cursor) {
            next.caret = static_cast<std::uint32_t>(std::clamp(each.start, 0, length));
            next.isCaretShown = each.length != 0;
        } else if (each.type == QInputMethodEvent::TextFormat) {
            // Platforms point out a part by the color behind it; underlines they give to all.
            const QBrush back = each.value.value<QTextFormat>().toCharFormat().background();
            const int from = std::clamp(each.start, 0, length);
            const int to = from + std::clamp(each.length, 0, length - from);
            if (back.style() != Qt::NoBrush && back.color().alpha() > 0 && to > from)
                next.marked.push_back({from, to - from, back.color()});
        }
    }

    Editor& editor = session_.editor();
    std::optional<Document> copy;
    try {
        const Transaction typed = insertComposed(editor.context(), text, replaced);
        Result<Document> made = applyToCopy(editor.document(), typed);
        if (made.ok() && typed.selectionAfter) {
            // The caret is behind the text, or behind marks that combine with its end.
            next.start = typed.selectionAfter->head;
            const Leaves leaves = leavesAround(made.value(), next.start.block);
            if (const Leaf* leaf = findLeaf(leaves, next.start.block)) {
                const std::size_t latest =
                    next.start.offset - std::min<std::size_t>(next.start.offset, text.size());
                const std::size_t found = (*leaf->paragraph)->text.rfind(text, latest);
                next.start.offset =
                    static_cast<std::uint32_t>(found == std::u16string::npos ? latest : found);
                copy = std::move(made).value();
            }
        }
    } catch (const std::bad_alloc&) {
        copy.reset();
    }
    if (!copy) { // nothing to show; the editor will say why when the text is committed
        dropComposition();
        return;
    }
    composition_ = std::move(next);
    session_.layout().showVersion(*copy);
    viewport()->update();
    showCaret(true);
}

// ---- The end ----

void PageCanvas::dropComposition() {
    if (!composition_)
        return;
    composition_.reset();
    session_.layout().showVersion(session_.editor().document());
    viewport()->update();
    showCaret(false);
}

void PageCanvas::endComposition() {
    if (!composition_)
        return;
    const bool isOurs = QGuiApplication::focusObject() == this;
    if (isOurs)
        QGuiApplication::inputMethod()->commit(); // most platforms send the text at once
    if (!composition_)
        return;
    const Composition left = *composition_;
    if (isOurs)
        resetInputMethod();
    commit(left.text, left.replaced);
}

void PageCanvas::resetInputMethod() {
    isResetting_ = true; // on Windows this sends the text
    const auto restore = qScopeGuard([this] { isResetting_ = false; });
    QGuiApplication::inputMethod()->reset();
}

// ---- What it asks and what is seen ----

QVariant PageCanvas::inputMethodQuery(Qt::InputMethodQuery query) const {
    switch (query) {
    case Qt::ImCursorRectangle:
        return QRect(viewport()->mapTo(this, caretArea().topLeft()), caretArea().size());
    case Qt::ImSurroundingText:
    case Qt::ImCursorPosition:
    case Qt::ImAnchorPosition:
    case Qt::ImCurrentSelection:
    case Qt::ImAbsolutePosition: // Qt's plugin for macOS works with this and the next two
    case Qt::ImTextBeforeCursor:
    case Qt::ImTextAfterCursor:
        break;
    default:
        return QAbstractScrollArea::inputMethodQuery(query);
    }
    const Selection selection =
        composition_ ? Selection{composition_->start, composition_->start} : session_.editor().selection();
    const Ref<Leaves> here = leavesAround(session_.layout().state(), selection.head.block);
    const Leaves& leaves = *here;
    const Leaf* leaf = findLeaf(leaves, selection.head.block);
    if (!leaf)
        return {};
    const std::u16string& text = (*leaf->paragraph)->text;
    const std::size_t caret = std::min<std::size_t>(selection.head.offset, text.size());
    std::size_t anchor = selection.anchor.offset;
    if (selection.anchor.block != selection.head.block) // the end of the paragraph on that side
        anchor = endsOf(leaves, selection).first == selection.anchor ? 0 : text.size();
    const std::size_t composed =
        composition_ ? std::min(static_cast<std::size_t>(composition_->text.size()), text.size() - caret) : 0;
    const Surroundings around = surroundingsOf(text, caret, anchor, composed);
    const auto [from, to] = std::minmax(around.caret, around.anchor);
    switch (query) {
    case Qt::ImSurroundingText:
        return QString::fromStdU16String(around.text);
    case Qt::ImCurrentSelection:
        return QString::fromStdU16String(around.text.substr(from, to - from));
    case Qt::ImTextBeforeCursor:
        return QString::fromStdU16String(around.text.substr(0, around.caret));
    case Qt::ImTextAfterCursor:
        return QString::fromStdU16String(around.text.substr(around.caret));
    case Qt::ImAbsolutePosition: // in the paragraph, which is all of the text that an input method sees
        return static_cast<int>(caret);
    default:
        return static_cast<int>(query == Qt::ImCursorPosition ? around.caret : around.anchor);
    }
}

void PageCanvas::drawComposition(QPainter& painter, std::size_t page) {
    if (!composition_)
        return;
    const Geometry geometry(session_.layout().state());
    const auto rectsOf = [&](int from, int length) {
        Position first = composition_->start, last = first;
        first.offset += static_cast<std::uint32_t>(from);
        last.offset += static_cast<std::uint32_t>(from + length);
        std::vector<PageRect> result =
            geometry.selectionRects({first, last}, 0, std::numeric_limits<std::size_t>::max(), nearPage());
        std::erase_if(result, [page](const PageRect& each) { return each.page != page; });
        return result;
    };
    const auto underline = [&](const std::vector<PageRect>& rects, double thickness) {
        for (const PageRect& each : rects) {
            const QRectF place = toViewport(page, each.rect);
            const double height = std::max(1.0, std::round(thickness * scale()));
            painter.fillRect(QRectF(place.left(), qRound(place.bottom()) - height, place.width(), height),
                             isDark(page, place) ? Qt::white : Qt::black);
        }
    };
    underline(rectsOf(0, static_cast<int>(composition_->text.size())), 0.75);
    for (const auto& [from, length, color] : composition_->marked) {
        const std::vector<PageRect> rects = rectsOf(from, length);
        shade(painter, page, rects, color);
        underline(rects, 1.5);
    }
}

} // namespace de
