// The part of PageCanvas that shows where the caret and the selection are.
#include "app/page_canvas.h"
#include "app/selection_ends.h"

#include <QColor>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyle>
#include <QStyleHints>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace de {

bool PageCanvas::isDark(std::size_t page, const QRectF& area) const {
    const auto known = pictures_.find(page);
    if (known == pictures_.end() || known->second.pixmap.isNull())
        return false;
    const Picture& picture = known->second;
    const QImage image = picture.pixmap.toImage(); // shares the pixels
    const double pixels = picture.scale / scale();
    const QPointF corner = pageRect(page).topLeft() * pixels + picture.part.topLeft().toPointF();
    constexpr int across = 16, down = 3;
    int seen = 0, dark = 0;
    for (int y = 0; y < down; ++y)
        for (int x = 0; x < across; ++x) {
            const QPointF place(area.left() + area.width() * (x + 0.5) / across,
                                area.top() + area.height() * (y + 0.5) / down);
            const QPoint at((place * pixels - corner).toPoint());
            if (!image.valid(at))
                continue;
            ++seen;
            dark += qGray(image.pixel(at)) < 100 ? 1 : 0; // as the painter decides on white text
        }
    return 2 * dark > seen;
}

// The ink of the page stays as it is, and the paper gets the color. Where the paper is dark, it gets lighter.
void PageCanvas::shade(QPainter& painter, std::size_t page, const std::vector<PageRect>& rects,
                       const QColor& color) {
    QPainterPath path, darkPath; // no more, so that no place gets the color twice
    path.setFillRule(Qt::WindingFill);
    darkPath.setFillRule(Qt::WindingFill);
    for (const PageRect& each : rects)
        if (const QRectF place = toViewport(page, each.rect); each.page == page)
            (isDark(page, place) ? darkPath : path).addRect(place);
    if (path.isEmpty() && darkPath.isEmpty())
        return;
    // Mixed with white until black text can be read on it, and more in a window without the focus.
    const float white = std::max(hasFocus() ? 0.F : 0.5F, 1 - 0.3F / std::max(1 - color.lightnessF(), 0.3F));
    const auto mixed = [white](float part) { return part + (1 - part) * white; };
    painter.save();
    painter.setClipRect(pageRect(page));
    painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    painter.fillPath(path,
                     QColor::fromRgbF(mixed(color.redF()), mixed(color.greenF()), mixed(color.blueF())));
    const auto dimmed = [strength = hasFocus() ? 1.F : 0.7F](float part) {
        return strength * (0.2F + 0.25F * part); // white text can be read on it
    };
    painter.setCompositionMode(QPainter::CompositionMode_Screen);
    painter.fillPath(darkPath,
                     QColor::fromRgbF(dimmed(color.redF()), dimmed(color.greenF()), dimmed(color.blueF())));
    painter.restore();
}

// ---- The caret and the selection ----

QRect PageCanvas::caretArea() const {
    if (!caretRect_)
        return {};
    const QRectF place = toViewport(caretRect_->page, caretRect_->rect);
    const int top = qRound(place.top());
    return {qRound(place.left()), top, style()->pixelMetric(QStyle::PM_TextCursorWidth, nullptr, this),
            qRound(place.bottom()) - top};
}

// It can be drawn beside its place: see drawCaret().
void PageCanvas::updateCaret() {
    const QRect area = caretArea();
    viewport()->update(area.adjusted(0, 0, area.width(), 0));
}

// Black, or white where the page is dark. Between a dark and a light side it would look like the edge between
// them, so there it moves to the right by its width.
void PageCanvas::drawCaret(QPainter& painter) {
    if (!caretRect_)
        return;
    const QRect area = caretArea();
    const int beside = std::max(area.height() / 2, 1); // more than the letter that it touches
    const auto isDarkFrom = [&](int left) {
        return isDark(caretRect_->page, QRectF(left, area.top(), beside, area.height()));
    };
    const bool isDarkLeft = isDarkFrom(area.left() - beside), isDarkRight = isDarkFrom(area.left());
    painter.fillRect(isDarkLeft == isDarkRight ? area : area.translated(area.width(), 0),
                     isDarkRight ? Qt::white : Qt::black);
}

Caret PageCanvas::shownCaret() const {
    if (dropAt_)
        return *dropAt_;
    if (!composition_)
        return caret();
    Position place = composition_->start;
    place.offset += composition_->caret;
    return {place, composition_->caret > 0 ? Affinity::Before : Affinity::After};
}

void PageCanvas::measure() {
    const Geometry geometry(session_.layout().state());
    const auto [first, last] = visiblePages();
    if (const std::optional<PageRect> picture = findSelectedPicture(); picture != picture_) {
        picture_ = picture;
        viewport()->update();
    }
    // A pull goes on when the picture is only out of sight.
    if (resizing_ && picture_ && picture_ != resizing_->picture)
        resizing_.reset();
    std::vector<PageRect> selected;
    if (!composition_ && !picture_) // which takes the place of the selection
        selected = selectedRects(first, last);
    if (selected != selected_) {
        selected_ = std::move(selected);
        viewport()->update();
    }
    if (const std::optional<PageRect> now = geometry.caretRect(shownCaret(), nearPage()); now != caretRect_) {
        updateCaret();
        caretRect_ = now;
        updateCaret();
    }
}

// Behind the pages that layout has got to, the canvas shows those of the version before.
std::vector<PageRect> PageCanvas::selectedRects(std::size_t first, std::size_t last) const {
    const LayoutState &now = session_.layout().state(), &before = session_.layout().lastComplete();
    Selection selection = session_.editor().selection();
    std::vector<PageRect> result = Geometry(now).selectionRects(selection, first, last, nearPage());
    first = std::max(first, now.pages.size());
    if (edited_ || now.isComplete() || first >= std::min(last, before.pages.size()))
        return result;
    for (Position* end : {&selection.anchor, &selection.head}) {
        const std::vector<Leaf>& leaves = before.leaves->all;
        const auto leaf = std::ranges::find(leaves, end->block, &Leaf::id);
        if (leaf == leaves.end() || !leaf->paragraph)
            return result;
        const std::size_t length = (*leaf->paragraph)->text.size();
        end->offset = static_cast<std::uint32_t>(std::min<std::size_t>(end->offset, length));
    }
    const std::span<const Ref<PageLayout>> pages = session_.layout().pages();
    for (const PageRect& each : Geometry(before).selectionRects(selection, first, last))
        if (pages[each.page] == before.pages[each.page]) // or else it is of a version between
            result.push_back(each);
    return result;
}

bool PageCanvas::hasSelection() const {
    const Selection& selection = session_.editor().selection();
    return selection.anchor != selection.head;
}

void PageCanvas::showCaret(bool isScrolling) {
    if (isScrolling || !hasSelection())
        session_.layout().ensureLaidOut(shownCaret().position);
    followSelection();
    measure();
    tellCutCaret();
    restartBlinking();
    updateMicroFocus();
    if (isScrolling && caretRect_)
        scrollTo(caretArea());
    Q_EMIT viewChanged();
}

void PageCanvas::scrollTo(const QRect& area) {
    constexpr int around = 10;
    const auto scroll = [](QScrollBar& bar, int from, int to, int length) {
        // What is larger than the view and in sight stays, or the view would jump between its ends.
        if (to - from > length - 2 * around && to > 0 && from < length)
            return;
        if (to > length - around)
            bar.setValue(bar.value() + to - length + around);
        else if (from < around)
            bar.setValue(bar.value() + from - around);
    };
    scroll(*horizontalScrollBar(), area.left(), area.right(), viewport()->width());
    scroll(*verticalScrollBar(), area.top(), area.bottom(), viewport()->height());
}

void PageCanvas::showSelection() {
    const auto isSeen = [this] {
        const auto isInView = [this](const PageRect& each) {
            return toViewport(each.page, each.rect).intersects(viewport()->rect().toRectF());
        };
        return std::ranges::any_of(selected_, isInView) || (picture_ && isInView(*picture_));
    };
    showCaret(false);
    if (!hasSelection() || isSeen())
        return;
    const Selection& selection = session_.editor().selection();
    const Caret start{endsOf(*leavesAround(session_.layout().state(), selection.head.block), selection).first,
                      Affinity::After};
    session_.layout().ensureLaidOut(start.position);
    measure();
    const std::optional<PageRect> place = Geometry(session_.layout().state()).caretRect(start, nearPage());
    if (place && !isSeen())
        scrollTo(toViewport(place->page, place->rect).toAlignedRect());
}

void PageCanvas::restartBlinking() {
    isCaretOn_ = true;
    updateCaret();
    const int time = QGuiApplication::styleHints()->cursorFlashTime();
    if (hasFocus() && time > 1)
        blink_.start(time / 2);
    else
        blink_.stop();
}

} // namespace de
