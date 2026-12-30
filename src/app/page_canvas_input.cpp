// The part of PageCanvas that turns keys and the mouse into commands and selections.
#include "app/one_step.h"
#include "app/page_canvas.h"
#include "app/selection_ends.h"
#include "core/commands/tables.h"
#include "core/commands/text.h"
#include "core/style/resolver.h"
#include "core/text/graphemes.h"

#include <QChar>
#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QString>
#include <QStringView>
#include <QStyleHints>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>

namespace de {

namespace {

constexpr std::size_t allPages = std::numeric_limits<std::size_t>::max();

struct MoveKey {
    QKeySequence::StandardKey move, select;
    Move to;
};
constexpr MoveKey moveKeys[] = {
    {QKeySequence::MoveToPreviousChar, QKeySequence::SelectPreviousChar, Move::Left},
    {QKeySequence::MoveToNextChar, QKeySequence::SelectNextChar, Move::Right},
    {QKeySequence::MoveToPreviousWord, QKeySequence::SelectPreviousWord, Move::WordLeft},
    {QKeySequence::MoveToNextWord, QKeySequence::SelectNextWord, Move::WordRight},
    {QKeySequence::MoveToPreviousLine, QKeySequence::SelectPreviousLine, Move::Up},
    {QKeySequence::MoveToNextLine, QKeySequence::SelectNextLine, Move::Down},
    {QKeySequence::MoveToStartOfLine, QKeySequence::SelectStartOfLine, Move::LineStart},
    {QKeySequence::MoveToEndOfLine, QKeySequence::SelectEndOfLine, Move::LineEnd},
    {QKeySequence::MoveToStartOfDocument, QKeySequence::SelectStartOfDocument, Move::DocumentStart},
    {QKeySequence::MoveToEndOfDocument, QKeySequence::SelectEndOfDocument, Move::DocumentEnd},
};

struct DeleteKey {
    QKeySequence::StandardKey key;
    DeleteUnit unit;
};
constexpr DeleteKey deleteKeys[] = {
    {QKeySequence::Backspace, DeleteUnit::GraphemeBefore},
    {QKeySequence::Delete, DeleteUnit::GraphemeAfter},
    {QKeySequence::DeleteStartOfWord, DeleteUnit::WordBefore},
    {QKeySequence::DeleteEndOfWord, DeleteUnit::WordAfter},
};

} // namespace

bool isTyped(const QKeyEvent& event) {
    const QString text = event.text();
    if (text.isEmpty())
        return false;
    const bool control = event.modifiers().testFlag(Qt::ControlModifier);
    const bool alt = event.modifiers().testFlag(Qt::AltModifier);
#ifdef Q_OS_MACOS
    constexpr bool isAltText = true; // Option types special characters
#else
    constexpr bool isAltText = false; // but AltGr can come as Ctrl and Alt
#endif
    if (event.modifiers().testFlag(Qt::MetaModifier) || (isAltText ? control : control != alt))
        return false;
    if (event.key() == Qt::Key_Backtab || !text.isValidUtf16()) // some platforms give Backtab a tab
        return false;
    return std::ranges::all_of(text.toUcs4(), [](char32_t each) {
        const QChar::Category category = QChar::category(each);
        const bool isMacKey = each >= 0xF700 && each < 0xF8FF; // arrows and the like; the last is its logo
        return each == U'\t' || QChar::isPrint(each) || category == QChar::Other_Format ||
               (category == QChar::Other_PrivateUse && !isMacKey);
    });
}

const Leaf* findLeaf(const Leaves& leaves, BlockId block) {
    const auto found = std::ranges::find(leaves.all, block, &Leaf::id);
    return found == leaves.all.end() || !found->paragraph ? nullptr : &*found;
}

// The first paragraph behind this block. Null if there is none.
const Leaf* nextText(const LayoutState& state, BlockId block) {
    const std::vector<Leaf>& leaves = state.leaves->all;
    const auto here = std::ranges::find(leaves, block, &Leaf::id);
    if (here == leaves.end())
        return nullptr;
    const auto found = std::find_if(std::next(here), leaves.end(),
                                    [](const Leaf& leaf) { return leaf.paragraph != nullptr; });
    return found == leaves.end() ? nullptr : &*found;
}

// ---- Commands ----

bool PageCanvas::run(const Command& command, Affinity caret, bool isShown) {
    endComposition();
    Editor& editor = session_.editor();
    QString reason, notice;
    try {
        const Result<Transaction> made = command(editor.context());
        if (const Result<void> result = made.ok() ? editor.run(made.value()) : made.error(); !result.ok())
            reason = QString::fromStdString(result.error().message);
        else if (editor.context().tracking && !made.value().steps.empty() &&
                 isNeverTracked(made.value().label))
            notice = tr("This change is not tracked.");
    } catch (const std::bad_alloc&) {
        reason = tr("out of memory");
    }
    if (!reason.isEmpty()) {
        Q_EMIT message(tr("Nothing was changed: %1.").arg(reason));
        Q_EMIT viewChanged(); // a menu entry that is a switch has moved already
        return false;
    }
    affinity_ = caret;
    wantedX_.reset();
    Q_EMIT message(notice);
    showCaret(isShown && !hasSelection());
    return true;
}

void PageCanvas::undo() { travel(true); }
void PageCanvas::redo() { travel(false); }

void PageCanvas::travel(bool isUndo) {
    endComposition();
    Editor& editor = session_.editor();
    if (!(isUndo ? editor.undoLabel() : editor.redoLabel()))
        return;
    if (!(isUndo ? editor.undo() : editor.redo())) {
        Q_EMIT message(tr("Nothing was changed: that is not possible now."));
        return;
    }
    nudged_.reset(); // presses on both sides of it do not follow one another
    affinity_ = Affinity::After;
    wantedX_.reset();
    Q_EMIT message({});
    if (hasSelection())
        showSelection();
    else
        showCaret(true);
}

// ---- Moving and selecting ----

void PageCanvas::select(Position anchor, Caret head, bool isScrolling) {
    if (!session_.editor().setSelection({anchor, head.position}).ok())
        return; // a place that an edit has taken away meanwhile
    affinity_ = head.affinity;
    wantedX_.reset();
    nudged_.reset();
    keysSelect_ = false;
    showCaret(isScrolling);
}

void PageCanvas::selectAll() {
    endComposition();
    const auto isText = [](const Leaf& leaf) { return leaf.paragraph != nullptr; };
    const Ref<Leaves> here =
        leavesAround(session_.layout().state(), session_.editor().selection().head.block);
    const std::vector<Leaf>& leaves = here->all;
    const auto first = std::ranges::find_if(leaves, isText);
    const auto last = std::find_if(leaves.rbegin(), leaves.rend(), isText);
    if (first == leaves.end())
        return;
    const auto length = static_cast<std::uint32_t>((*last->paragraph)->text.size());
    select({first->id(), 0}, {{last->id(), length}, Affinity::Before}, false);
}

void PageCanvas::move(Move move, bool isSelecting) {
    endComposition();
    LayoutController& layout = session_.layout();
    const Selection selection = session_.editor().selection();
    if (!isSelecting && selection.anchor != selection.head && (move == Move::Left || move == Move::Right)) {
        const Ref<Leaves> leaves = leavesAround(layout.state(), selection.head.block);
        const auto [from, to] = endsOf(*leaves, selection);
        const Caret first{from, Affinity::After}, last{to, Affinity::Before};
        layout.ensureLaidOut(to);
        const Geometry geometry(layout.state());
        const auto start = geometry.caretRect(first, nearPage()), end = geometry.caretRect(last, nearPage());
        bool isFirstLeft = true;
        if (start && end &&
            geometry.moveCaret(first, Move::LineStart, 0, nearPage()) ==
                geometry.moveCaret(last, Move::LineStart, 0, nearPage())) {
            isFirstLeft = start->rect.x <= end->rect.x;
        } else if (const Leaf* leaf = findLeaf(*leaves, from.block)) { // on several lines
            isFirstLeft = !StyleResolver()
                               .paragraph(layout.state().document, (*leaf->paragraph)->props, leaf->place)
                               ->rightToLeft.value_or(false);
        }
        const Caret goal = (move == Move::Left) == isFirstLeft ? first : last;
        select(goal.position, goal);
        return;
    }

    layout.ensureLaidOut(selection.head);
    if (move == Move::DocumentEnd && !edited_)
        layout.ensurePage(allPages);
    std::optional<Emu> wanted;
    if (move == Move::Up || move == Move::Down) {
        wanted = wantedX_;
        if (const auto place = Geometry(layout.state()).caretRect(caret(), nearPage()); place && !wanted)
            wanted = place->rect.x;
    }
    const auto next = [&] {
        return Geometry(layout.state()).moveCaret(caret(), move, wanted.value_or(0), nearPage());
    };
    Caret goal = next();
    const bool isWithinPages = move == Move::Up || move == Move::LineStart || move == Move::LineEnd ||
                               move == Move::DocumentStart || move == Move::DocumentEnd;
    if (goal == caret() && !isWithinPages) { // perhaps only for want of the next page
        if (const Leaf* following = nextText(layout.state(), selection.head.block))
            layout.ensureLaidOut({following->id(), 0});
        goal = next();
    }
    select(isSelecting ? selection.anchor : goal.position, goal);
    wantedX_ = wanted;
}

void PageCanvas::movePage(bool isDown, bool isSelecting) {
    endComposition();
    session_.layout().ensureLaidOut(session_.editor().selection().head);
    if (!caretRect_)
        return;
    if (edited_) { // which is on this page only
        move(isDown ? Move::DocumentEnd : Move::DocumentStart, isSelecting);
        return;
    }
    const PageRect before = *caretRect_;
    const Emu wanted = wantedX_.value_or(before.rect.x);
    Rect place = before.rect;
    place.x = wanted;
    const int step = isDown ? verticalScrollBar()->pageStep() : -verticalScrollBar()->pageStep();
    const std::optional<Caret> goal =
        caretAt(toViewport(before.page, place).center() + QPointF(0, step), true);
    verticalScrollBar()->setValue(verticalScrollBar()->value() + step);
    if (!goal || Geometry(session_.layout().state()).caretRect(*goal) == before) {
        // Nothing is there but the rest of the page, or a line that is higher than the view.
        wantedX_ = wanted;
        move(isDown ? Move::Down : Move::Up, isSelecting);
        return;
    }
    select(isSelecting ? session_.editor().selection().anchor : goal->position, *goal);
    wantedX_ = wanted;
}

// ---- Keys ----

void PageCanvas::keyPressEvent(QKeyEvent* event) {
    if ((resizing_ || pulling_ || moving_) && event->key() == Qt::Key_Escape) {
        endDrag();
        return;
    }
    if (isPainting() && event->key() == Qt::Key_Escape) {
        takeBrush(Brush::None);
        return;
    }
    if (event->key() == Qt::Key_Escape) {
        if (leaveFloat())
            return;
        if (edited_)
            leaveHeader();
        else if (!leaveNote())
            Q_EMIT escapePressed();
        return;
    }
    const Qt::KeyboardModifiers held = event->modifiers() & ~(Qt::KeypadModifier | Qt::ShiftModifier);
    if ((event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab) && held == Qt::NoModifier) {
        typeTab(event->key() == Qt::Key_Backtab || event->modifiers().testFlag(Qt::ShiftModifier));
        return;
    }
#ifdef Q_OS_MACOS
    constexpr Qt::KeyboardModifier forText = Qt::AltModifier; // Command and Tab goes to another app
#else
    constexpr Qt::KeyboardModifier forText = Qt::ControlModifier;
#endif
    if (event->key() == Qt::Key_Tab && event->modifiers() == forText) {
        insertTab();
        return;
    }
    // While Shift and arrows are selecting, over the anchor of a picture too, they go on selecting.
    const bool isShift = event->modifiers().testFlag(Qt::ShiftModifier);
    if (held == Qt::NoModifier && !(isShift && keysSelect_) && nudge(event->key(), isShift))
        return;
    for (const auto& [move, select, to] : moveKeys)
        if (event->matches(move) || event->matches(select)) {
            this->move(to, event->matches(select));
            keysSelect_ = event->matches(select);
            return;
        }
    for (const bool isDown : {false, true}) {
        const bool isSelecting =
            event->matches(isDown ? QKeySequence::SelectNextPage : QKeySequence::SelectPreviousPage);
        if (isSelecting ||
            event->matches(isDown ? QKeySequence::MoveToNextPage : QKeySequence::MoveToPreviousPage)) {
            movePage(isDown, isSelecting);
            keysSelect_ = isSelecting;
            return;
        }
    }
    // Qt calls only some rarer keys Backspace.
    const bool isBackspace =
        event->key() == Qt::Key_Backspace &&
        (event->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier)) == Qt::NoModifier;
    for (const auto& [key, unit] : deleteKeys)
        if (event->matches(key) || (isBackspace && key == QKeySequence::Backspace)) {
            run([unit](const EditContext& context) { return deleteSelection(context, unit); });
            return;
        }
    if (event->matches(QKeySequence::InsertLineSeparator)) {
        run([](const EditContext& context) { return insertText(context, u"\n"); });
    } else if (event->matches(QKeySequence::InsertParagraphSeparator)) {
        run(splitParagraph);
    } else if (isTyped(*event)) {
        const std::u16string text = event->text().toStdU16String();
        run([&text](const EditContext& context) { return insertText(context, text); }, Affinity::Before);
    } else {
        event->ignore();
    }
}

bool PageCanvas::focusNextPrevChild(bool /*next*/) { return false; }

void PageCanvas::focusInEvent(QFocusEvent* /*event*/) {
    restartBlinking();
    viewport()->update();
}

void PageCanvas::focusOutEvent(QFocusEvent* event) {
    // Behind a menu the text can go on, and what is chosen there ends it if need be.
    if (event->reason() != Qt::PopupFocusReason && event->reason() != Qt::MenuBarFocusReason)
        endComposition();
    blink_.stop();
    viewport()->update();
}

// ---- Mouse ----

std::optional<Caret> PageCanvas::caretAt(QPointF at, bool isDragging) {
    if (edited_ && isDragging) {
        const QPointF point = onPage(edited_->page, at);
        return Geometry(session_.layout().state())
            .hitTest(edited_->page, {fromPoints(point.x()), fromPoints(point.y())}, edited_->area.kind);
    }
    session_.layout().ensurePage(placeAt(at).page);
    const Place place = placeAt(at); // there may be fewer pages now
    const Geometry geometry(session_.layout().state());
    if (isDragging) { // a selection stays in its text
        const Ref<Story> note =
            noteAround(session_.editor().document(), session_.editor().selection().anchor.block);
        return note ? geometry.hitTest(place.page, place.point, RegionKind::Note, note->id)
                    : geometry.hitTest(place.page, place.point);
    }
    const std::optional<PageArea> area = geometry.areaAt(place.page, place.point);
    if (!edited_ && !(area && area->kind == RegionKind::Note))
        return geometry.hitTest(place.page, place.point);
    return area && isHere(*area) ? geometry.hitTest(place.page, place.point, area->kind) : std::nullopt;
}

std::pair<Position, Position> PageCanvas::unitAt(const Caret& caret) const {
    const Position& at = caret.position;
    const Ref<Leaves> leaves = leavesAround(session_.layout().state(), at.block);
    const Leaf* leaf = findLeaf(*leaves, at.block);
    if (!leaf || unit_ == Unit::Character)
        return {at, at};
    const std::u16string& text = (*leaf->paragraph)->text;
    WordRange range{0, text.size()};
    if (unit_ == Unit::Word) // of the letter that was hit
        range = wordAt(text, caret.affinity == Affinity::Before && at.offset > 0 ? at.offset - 1 : at.offset);
    return {{at.block, static_cast<std::uint32_t>(range.begin)},
            {at.block, static_cast<std::uint32_t>(range.end)}};
}

bool PageCanvas::press(QPointF at, Unit unit) {
    endComposition();
    const std::optional<Caret> caret = caretAt(at);
    if (!caret) {
        if (edited_)
            Q_EMIT message(tr("To leave the header or footer, press Esc or double-click the text."));
        return false;
    }
    if (edited_)
        edited_->page = placeAt(at).page; // the same header can be on many
    unit_ = unit;
    pointer_ = at;
    dragged_ = unitAt(*caret);
    select(dragged_->first, unit == Unit::Character ? *caret : Caret{dragged_->second, Affinity::Before},
           false);
    return true;
}

void PageCanvas::drag(QPointF to) {
    endComposition();
    if (beside_) {
        dragBeside(to);
        return;
    }
    const std::optional<Caret> caret = caretAt(to, true);
    if (!caret || !dragged_)
        return;
    const auto [from, end] = unitAt(*caret);
    const auto [first, last] = *dragged_;
    if (endsOf(*leavesAround(session_.layout().state(), first.block), {first, from}).first == first)
        select(first, unit_ == Unit::Character ? *caret : Caret{end, Affinity::Before}, false);
    else
        select(last, unit_ == Unit::Character ? *caret : Caret{from, Affinity::After}, false);
}

void PageCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton && QGuiApplication::clipboard()->supportsSelection()) { // X11
        const bool isText = press(event->position(), Unit::Character);
        endDrag();
        if (isText)
            pastePlain(QClipboard::Selection);
        return;
    }
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    const QStyleHints& hints = *QGuiApplication::styleHints();
    const bool isThird =
        doubleClickTime_ &&
        event->timestamp() - *doubleClickTime_ <
            static_cast<std::uint64_t>(hints.mouseDoubleClickInterval()) &&
        (event->position() - doubleClickedAt_).manhattanLength() <= hints.mouseDoubleClickDistance();
    doubleClickTime_.reset();
    const bool isSelecting = event->modifiers().testFlag(Qt::ShiftModifier);
    if (startResizing(event->position()) || (!isSelecting && startPulling(event->position())))
        return;
    if (isSelecting && selectBesidePointer(event->position(), true))
        return;
    if (isSelecting) {
        endComposition();
        const Position anchor = session_.editor().selection().anchor;
        unit_ = Unit::Character;
        dragged_ = {anchor, anchor};
        pointer_ = event->position();
        drag(pointer_);
    } else if (selectPictureAt(event->position(), event->modifiers().testFlag(Qt::ControlModifier))) {
        startMoving(event->position());
    } else if (!selectBesidePointer(event->position())) {
        press(event->position(), isThird ? Unit::Paragraph : Unit::Character);
    }
}

// On what is painted as selected, or for a selection of text also beside it: in a short or empty line.
bool PageCanvas::isOnSelection(QPointF at) {
    if (!hasSelection() || session_.layout().state().pages.empty())
        return false;
    const Selection selection = session_.editor().selection();
    const std::optional<TableArea> cells = touchedArea(session_.editor().document(), selection);
    if (const std::optional<Caret> caret = cells && !cells->isOneCell ? std::nullopt : caretAt(at)) {
        const Ref<Leaves> here = leavesAround(session_.layout().state(), selection.head.block);
        const auto order = [&here](const Position& of) {
            const auto leaf = std::ranges::find(here->all, of.block, &Leaf::id);
            return std::pair{leaf - here->all.begin(), of.offset};
        };
        const auto [from, to] = endsOf(*here, selection);
        if (std::ranges::find(here->all, caret->position.block, &Leaf::id) != here->all.end() &&
            order(from) <= order(caret->position) && order(caret->position) <= order(to))
            return true;
    }
    const std::size_t page = placeAt(at).page;
    return std::ranges::any_of(selectedRects(page, page + 1), [this, at](const PageRect& each) {
        return toViewport(each.page, each.rect).contains(at);
    });
}

void PageCanvas::contextMenuEvent(QContextMenuEvent* event) {
    endDrag();
    event->accept();
    QPoint at = event->globalPos();
    if (event->reason() == QContextMenuEvent::Keyboard) {
        // At the caret or the picture beside the text, or as near to it as the view goes.
        const std::optional<OnPage> picture = selectedFloat();
        const QRect caret =
            picture ? toViewport(picture->page, picture->picture.rect).toRect().translated(viewport()->pos())
                    : inputMethodQuery(Qt::ImCursorRectangle).toRect();
        const QRect view = viewport()->geometry();
        at = mapToGlobal(QPoint(std::clamp(caret.left(), view.left(), view.right()),
                                std::clamp(caret.bottom(), view.top(), view.bottom())));
    } else if (!isOnSelection(event->pos()) && !selectPictureAt(event->pos())) {
        if (!press(event->pos(), Unit::Character))
            return; // or the menu would be about the text somewhere else
        endDrag();
    }
    Q_EMIT contextMenuWanted(at);
}

void PageCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    if (const std::optional<EditedPart> under = areaUnder(event->position());
        under && !isHere(under->area) && !handleUnder(event->position())) {
        if (under->area.kind == RegionKind::Body || under->area.kind == RegionKind::Note)
            leaveHeader();
        else
            editHeader(under->area.kind, under->page, placeAt(event->position()).point);
        return;
    }
    if (handleUnder(event->position()) || selectPictureAt(event->position())) {
        Q_EMIT pictureActivated();
        return;
    }
    if (startPulling(event->position()) || selectBesidePointer(event->position()))
        return;
    doubleClickTime_ = event->timestamp();
    doubleClickedAt_ = event->position();
    press(event->position(), Unit::Word);
}

void PageCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (!event->buttons().testFlag(Qt::LeftButton)) // the release went elsewhere
        endDrag();
    if (resizing_)
        resizeTo(event->position());
    else if (pulling_)
        pullTo(event->position());
    else if (moving_)
        moveTo(event->position());
    else if (event->buttons() == Qt::NoButton)
        showPointer(event->position());
    const bool isMoving = moving_ && moving_->isDragged;
    if (!dragged_ && !beside_ && !isMoving)
        return;
    pointer_ = event->position();
    if (!isMoving)
        drag(pointer_);
    if ((!dragged_ && !beside_ && !isMoving) || viewport()->rect().toRectF().contains(pointer_))
        dragScroll_.stop();
    else if (!dragScroll_.isActive())
        dragScroll_.start();
}

void PageCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton)
        return;
    finishResizing();
    finishPulling();
    finishMoving(event->position());
    const bool hasSelected = (dragged_ || beside_) && hasSelection();
    endDrag();
    if (isPainting() && hasSelected)
        paintFormat();
}

void PageCanvas::endDrag() {
    dragged_.reset();
    beside_.reset();
    dragScroll_.stop();
    const bool wasPulling = std::exchange(pulling_, {}).has_value();
    const bool wasMoving = std::exchange(moving_, {}).has_value();
    if (std::exchange(resizing_, {}) || wasPulling || wasMoving)
        viewport()->update();
}

// The farther the pointer is outside, the faster.
void PageCanvas::scrollWhileDragging() {
    const auto scroll = [](QScrollBar& bar, double at, int length) {
        const double outside = at < 0 ? at : std::max(at - length, 0.0);
        bar.setValue(bar.value() + qRound(outside / 2));
    };
    scroll(*horizontalScrollBar(), pointer_.x(), viewport()->width());
    scroll(*verticalScrollBar(), pointer_.y(), viewport()->height());
    if (moving_) {
        session_.layout().ensurePage(placeAt(pointer_).page);
        viewport()->update();
    } else {
        drag(pointer_);
    }
}

} // namespace de
