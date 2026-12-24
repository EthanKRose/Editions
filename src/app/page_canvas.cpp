#include "app/page_canvas.h"

#include "platform/image_painter.h"
#include "platform/placed_images.h"

#include <QColor>
#include <QNativeGestureEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPalette>
#include <QRegion>
#include <QScrollBar>
#include <QWheelEvent>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iterator>
#include <utility>

namespace de {

namespace {

constexpr double margin = 24, gap = 16; // around and between the pages, in logical pixels
constexpr double zoomSteps[] = {0.25, 0.5, 0.75, 1, 1.25, 1.5, 2, 3, 4};
// For one page. Of a larger one, there is a picture only of the part that is visible.
constexpr double maxPictureBytes = 64.0 * 1024 * 1024;

} // namespace

PageCanvas::PageCanvas(DocumentSession& session, QWidget* parent)
    : QAbstractScrollArea(parent), session_(session) {
    setAccessibleName(tr("Document"));
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setInputMethodHints(Qt::ImhMultiLine);
    setFrameShape(QFrame::NoFrame);
    viewport()->setBackgroundRole(QPalette::Dark);
    horizontalScrollBar()->setSingleStep(20);
    verticalScrollBar()->setSingleStep(20);

    neighbours_.setSingleShot(true);
    connect(&neighbours_, &QTimer::timeout, this, [this] {
        const auto [first, last] = visiblePages();
        if (first > 0)
            refresh(first - 1, true);
        if (last < places_.size())
            refresh(last, true);
    });
    connect(&images_, &ImageStore::imageReady, this, &PageCanvas::showImage);
    gesture_.setSingleShot(true);
    gesture_.setInterval(std::chrono::milliseconds{150});
    connect(&gesture_, &QTimer::timeout, this, [this] {
        held_.reset();
        viewport()->update();
    });
    connect(&session_.layout(), &LayoutController::layoutChanged, this, &PageCanvas::showLayout);
    connect(&blink_, &QTimer::timeout, this, [this] {
        isCaretOn_ = !isCaretOn_;
        updateCaret();
    });
    dragScroll_.setInterval(std::chrono::milliseconds{30});
    connect(&dragScroll_, &QTimer::timeout, this, &PageCanvas::scrollWhileDragging);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setAcceptDrops(true);
    viewport()->setMouseTracking(true); // or a move without a button, which ends a drag, would not come
    // Comes after the layout of the new version, for which the session registered first.
    changes_ = session_.editor().onChange([this](const Change& change) {
        endDrag(); // which knows places in the old text
        moveArrivals(change);
        for (Position* end : {&bodySelection_.anchor, &bodySelection_.head})
            *end = change.mapping.map(*end, Gravity::Before).pos;
        if (!composition_)
            return;
        composition_.reset();
        resetInputMethod();
        showCaret(false);
    });
    arrange();
    followSelection();
    measure();
}

// ---- Where the pages are ----

double PageCanvas::snapped(double length) const {
    return std::round(length * devicePixelRatioF()) / devicePixelRatioF();
}

bool PageCanvas::arrange() {
    std::vector<QRectF> places;
    double top = margin, width = 0;
    for (const Ref<PageLayout>& page : session_.layout().pages()) {
        const QSizeF size(snapped(toPoints(page->width) * scale()),
                          snapped(toPoints(page->height) * scale()));
        places.emplace_back(QPointF(-size.width() / 2, top), size);
        top += size.height() + gap;
        width = std::max(width, size.width());
    }
    const bool isNew = places != places_;
    held_.reset();
    places_ = std::move(places);

    const auto setUp = [](QScrollBar& bar, double content, int view) {
        bar.setPageStep(view);
        bar.setRange(0, std::max(0, static_cast<int>(std::ceil(content)) - view));
    };
    setUp(*verticalScrollBar(), top - gap + margin, viewport()->height());
    setUp(*horizontalScrollBar(), width + 2 * margin, viewport()->width());
    return isNew;
}

QPointF PageCanvas::exactCorner(std::size_t page) const {
    const QScrollBar& bar = *horizontalScrollBar();
    const double middle = (viewport()->width() + bar.maximum()) / 2.0 - bar.value();
    return places_[page].topLeft() + QPointF(middle, -verticalScrollBar()->value());
}

QRectF PageCanvas::pageRect(std::size_t page) const {
    if (page >= places_.size())
        return {};
    const QPointF corner = exactCorner(page);
    // The pixels are those of the window, and at a scale like 150% the viewport can begin between two.
    const QPointF start = viewport()->mapTo(window(), QPoint());
    return {QPointF(snapped(start.x() + corner.x()) - start.x(), snapped(start.y() + corner.y()) - start.y()),
            places_[page].size()};
}

QPointF PageCanvas::onPage(std::size_t page, QPointF at) const {
    return (at - pageRect(page).topLeft()) / scale();
}

QRectF PageCanvas::toViewport(std::size_t page, const Rect& rect) const {
    const QPointF corner(toPoints(rect.x), toPoints(rect.y));
    return {pageRect(page).topLeft() + corner * scale(),
            QSizeF(toPoints(rect.width), toPoints(rect.height)) * scale()};
}

PageCanvas::PageRange PageCanvas::visiblePages() const {
    const double top = verticalScrollBar()->value();
    const auto first = std::ranges::upper_bound(places_, top, {}, &QRectF::bottom);
    const auto last = std::ranges::lower_bound(places_, top + viewport()->height(), {}, &QRectF::top);
    const auto indexOf = [this](auto place) { return static_cast<std::size_t>(place - places_.begin()); };
    return {indexOf(first), std::max(indexOf(first), indexOf(last))};
}

PageCanvas::Place PageCanvas::placeAt(QPointF at) const {
    const double y = at.y() + verticalScrollBar()->value();
    const auto next = std::ranges::upper_bound(places_, y + gap / 2, {}, &QRectF::top);
    const auto page = static_cast<std::size_t>(std::max<std::ptrdiff_t>(next - places_.begin() - 1, 0));
    const QPointF point = onPage(page, at);
    return {page, {fromPoints(point.x()), fromPoints(point.y())}};
}

QPoint PageCanvas::scrolled() const { return {horizontalScrollBar()->value(), verticalScrollBar()->value()}; }

std::size_t PageCanvas::currentPage() const {
    const QRectF view = viewport()->rect().toRectF();
    const auto [first, last] = visiblePages();
    for (std::size_t page = first; page < last; ++page)
        if (view.contains(QPointF(view.center().x(), pageRect(page).center().y())))
            return page;
    return placeAt(view.center()).page;
}

void PageCanvas::viewMoved() {
    measure();
    // The pointer is over another place now.
    if (resizing_ && !resizing_->moved.isNull())
        resizeTo(pointer_);
    if (pulling_ && pulling_->isDragged)
        pullTo(pointer_);
    session_.layout().setVisibleEnd(std::max<std::size_t>(visiblePages().last, 1));
    updateMicroFocus(); // the caret may have moved
    Q_EMIT viewChanged();
}

void PageCanvas::showLayout(std::size_t first, std::size_t last) {
    if (arrange() || edited_) { // the sign and the pale parts move with the edge of the header
        viewport()->update();
    } else {
        const PageRange visible = visiblePages();
        for (std::size_t page = std::max(first, visible.first); page < std::min(last, visible.last); ++page)
            if (const std::optional<Rect> area = refresh(page))
                viewport()->update(toViewport(page, *area).toAlignedRect());
    }
    viewMoved();
}

// ---- Zoom ----

void PageCanvas::setZoom(double zoom, QPointF fixed) {
    const bool isHeld = held_ && held_->at == fixed && held_->scrolled == scrolled();
    const Place place = isHeld ? held_->place : placeAt(fixed);
    zoom_ = std::clamp(zoom, minZoom, maxZoom);
    arrange();
    // From the exact corner, or else it would be rounded once more than it has to be.
    const QPointF corner = place.page < places_.size() ? exactCorner(place.page) : QPointF();
    const QPointF moved =
        corner + QPointF(toPoints(place.point.x), toPoints(place.point.y)) * scale() - fixed;
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + qRound(moved.x()));
    verticalScrollBar()->setValue(verticalScrollBar()->value() + qRound(moved.y()));
    if (gesture_.isActive())
        held_ = Held{fixed, place, scrolled()};
    viewport()->update();
    viewMoved();
}

void PageCanvas::setZoom(double zoom) { setZoom(zoom, viewport()->rect().toRectF().center()); }

void PageCanvas::zoomIn() {
    const auto* next = std::ranges::upper_bound(zoomSteps, zoom_);
    if (next != std::end(zoomSteps))
        setZoom(*next);
}

void PageCanvas::zoomOut() {
    const auto* here = std::ranges::lower_bound(zoomSteps, zoom_);
    if (here != std::begin(zoomSteps))
        setZoom(*std::prev(here));
}

// ---- Pictures ----

std::vector<std::size_t> PageCanvas::cachedPages() const {
    std::vector<std::size_t> result;
    for (const auto& [page, picture] : pictures_)
        if (!picture.pixmap.isNull())
            result.push_back(page);
    return result;
}

std::size_t PageCanvas::pictureBytes() const {
    std::size_t result = 0;
    for (const auto& [page, picture] : pictures_)
        result += static_cast<std::size_t>(picture.pixmap.width()) *
                  static_cast<std::size_t>(picture.pixmap.height()) * 4;
    return result;
}

void PageCanvas::draw(QPixmap& pixmap, QPoint from, const PageLayout& page, const QRect& area) {
    QPainter painter(&pixmap);
    painter.translate(-from.toPointF() / devicePixelRatioF());
    drawPage(painter, page, area);
}

std::optional<Rect> PageCanvas::refresh(std::size_t index, bool isAhead) {
    const Ref<PageLayout>& page = session_.layout().pages()[index];
    Picture& picture = pictures_[index];
    const double pixels = devicePixelRatioF();
    const double exact = scale() * pixels;
    const QPointF corner = pageRect(index).topLeft();

    std::optional<Rect> changed = Rect{0, 0, page->width, page->height};
    if (picture.page && !picture.isOld && picture.scale == exact && picture.page->width == page->width &&
        picture.page->height == page->height) {
        const Ref<PageLayout> before = std::exchange(picture.page, page);
        changed = before == page ? std::nullopt : changedArea(*before, *page);
        if (changed && !picture.pixmap.isNull()) {
            images_.beginPaint(isAhead);
            const QRectF area = toViewport(index, *changed).translated(-corner);
            draw(picture.pixmap, picture.part.topLeft(), *page,
                 QRectF(area.topLeft() * pixels, area.size() * pixels).toAlignedRect());
        }
    } else {
        picture = {page, exact, {}, {}, false};
    }

    const QRect whole(QPoint(), (places_[index].size() * pixels).toSize());
    QRect part = whole;
    if (static_cast<double>(whole.width()) * whole.height() * 4 > maxPictureBytes)
        part &= QRectF(-corner * pixels, viewport()->size().toSizeF() * pixels).toAlignedRect();
    if (part.isEmpty() || picture.part.contains(part))
        return changed;
    QPixmap next(part.size());
    next.setDevicePixelRatio(pixels);
    if (!picture.pixmap.isNull()) // the user scrolls: most of it is there
        QPainter(&next).drawPixmap((picture.part.topLeft() - part.topLeft()).toPointF() / pixels,
                                   picture.pixmap);
    images_.beginPaint(isAhead);
    for (const QRect& missing : QRegion(part) - picture.part)
        draw(next, part.topLeft(), *page, missing);
    picture.part = part;
    picture.pixmap = std::move(next);
    return changed;
}

// The painter begins at the corner of the page. The area is in pixels of the device from there, whole ones,
// or else an edge would mix the old picture with the new one.
void PageCanvas::drawPage(QPainter& painter, const PageLayout& page, const QRect& area) {
    const double pixels = devicePixelRatioF();
    const QRectF whole(area.topLeft().toPointF() / pixels, area.size().toSizeF() / pixels);
    painter.fillRect(whole, Qt::white);
    painter.scale(scale(), scale());
    const auto length = [this](double value) { return fromPoints(value / scale()); };
    painter_.paint(painter, page,
                   {Rect{length(whole.x()), length(whole.y()), length(whole.width()), length(whole.height())},
                    &images_});
}

void PageCanvas::showImage(const Blob& blob) {
    for (auto& [index, picture] : pictures_) {
        if (picture.pixmap.isNull() || index >= places_.size())
            continue;
        if (picture.scale != scale() * devicePixelRatioF()) { // a zoom gesture, which ends with a new one
            picture.isOld = true;
            continue;
        }
        for (const PlacedImage& each : placedImages(*picture.page))
            if (each.image->blob == blob) {
                // Exactly its pixels, as the picture beside it may be gone and would leave a grey line.
                const double pixels = devicePixelRatioF();
                const QRectF area = toViewport(index, each.rect);
                const QRectF onPage = area.translated(-pageRect(index).topLeft());
                draw(picture.pixmap, picture.part.topLeft(), *picture.page,
                     pixelsOf(QRectF(onPage.topLeft() * pixels, onPage.size() * pixels)));
                viewport()->update(area.adjusted(-1, -1, 1, 1).toAlignedRect());
            }
    }
}

// ---- Events ----

void PageCanvas::paintEvent(QPaintEvent* event) {
    const auto [first, last] = visiblePages();
    const std::size_t gone = std::erase_if(
        pictures_, [first, last](const auto& each) { return each.first + 1 < first || each.first > last; });
    if (gone > 0) // the user has scrolled on
        images_.dropWaiting([this](const Blob& blob) {
            return std::ranges::any_of(pictures_, [&](const auto& each) {
                return std::ranges::any_of(placedImages(*each.second.page), [&](const PlacedImage& placed) {
                    return placed.image->blob == blob;
                });
            });
        });
    QPainter painter(viewport());
    const QColor highlight =
        palette().color(hasFocus() || matches_ ? QPalette::Active : QPalette::Inactive, QPalette::Highlight);
    const auto drawMarks = [&](std::size_t page) {
        drawHeaderState(painter, page, *pictures_[page].page);
        drawMatches(painter, page);
        shade(painter, page, selected_, highlight);
        drawComposition(painter, page);
    };
    for (std::size_t page = first; page < last; ++page) {
        const QRectF place = pageRect(page);
        painter.fillRect(place.adjusted(-1, -1, 1, 1), palette().color(QPalette::Mid)); // a thin frame
        const QRectF area = place & event->rect().toRectF();
        if (area.isEmpty())
            continue;
        const auto known = pictures_.find(page);
        if (gesture_.isActive() && known != pictures_.end() && !known->second.pixmap.isNull()) {
            const auto& [layout, before, part, pixmap, isOld] = known->second;
            const double larger = scale() / before; // logical pixels now for a device pixel then
            painter.fillRect(place, Qt::white);     // a picture of a part may not reach everywhere
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawPixmap(
                QRectF(place.topLeft() + part.topLeft().toPointF() * larger, part.size().toSizeF() * larger),
                pixmap, pixmap.rect().toRectF());
            drawMarks(page);
            continue;
        }
        refresh(page);
        const Picture& picture = pictures_[page];
        painter.drawPixmap(place.topLeft() + picture.part.topLeft().toPointF() / devicePixelRatioF(),
                           picture.pixmap);
        drawMarks(page);
    }
    const Selection& selection = session_.editor().selection();
    const bool hasCaret = composition_ ? composition_->isCaretShown : selection.anchor == selection.head;
    drawPictureFrame(painter);
    drawPulling(painter);
    if (dropAt_ || (isCaretOn_ && hasFocus() && hasCaret))
        drawCaret(painter);
    if (!gesture_.isActive())
        neighbours_.start(0);
}

void PageCanvas::resizeEvent(QResizeEvent* /*event*/) {
    arrange();
    viewMoved();
}

void PageCanvas::scrollContentsBy(int /*dx*/, int /*dy*/) {
    viewport()->update();
    viewMoved();
}

void PageCanvas::wheelEvent(QWheelEvent* event) {
    if (!event->modifiers().testFlag(Qt::ControlModifier)) {
        QAbstractScrollArea::wheelEvent(event);
        return;
    }
    gesture_.start();
    setZoom(zoom_ * std::pow(1.1, event->angleDelta().y() / 120.0), event->position());
    event->accept();
}

bool PageCanvas::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::NativeGesture) {
        const auto& gesture = static_cast<const QNativeGestureEvent&>(*event);
        if (gesture.gestureType() == Qt::ZoomNativeGesture) {
            gesture_.start();
            setZoom(zoom_ * (1 + gesture.value()), gesture.position());
            return true;
        }
    } else if (event->type() == QEvent::DevicePixelRatioChange) {
        arrange();
        viewport()->update();
        viewMoved();
    }
    return QAbstractScrollArea::viewportEvent(event);
}

} // namespace de
