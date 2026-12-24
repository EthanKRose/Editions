#include "app/page_canvas.h"

#include "platform/placed_images.h"

#include <QColor>
#include <QGuiApplication>
#include <QImage>
#include <QNativeGestureEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QRegion>
#include <QScrollBar>
#include <QStyle>
#include <QStyleHints>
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
        if (!composition_)
            return;
        composition_.reset();
        resetInputMethod();
        showCaret(false);
    });
    arrange();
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

QRectF PageCanvas::pageRect(std::size_t page) const {
    if (page >= places_.size())
        return {};
    const QScrollBar& bar = *horizontalScrollBar();
    const double middle = (viewport()->width() + bar.maximum()) / 2.0 - bar.value();
    const QRectF& place = places_[page];
    // The pixels are those of the window, and at a scale like 150% the viewport can begin between two.
    const QPointF start = viewport()->mapTo(window(), QPoint());
    return {QPointF(snapped(start.x() + middle + place.x()) - start.x(),
                    snapped(start.y() + place.y() - verticalScrollBar()->value()) - start.y()),
            place.size()};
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
    const QPointF point = (at - pageRect(page).topLeft()) / scale();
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
    session_.layout().setVisibleEnd(std::max<std::size_t>(visiblePages().last, 1));
    updateMicroFocus(); // the caret may have moved
    Q_EMIT viewChanged();
}

void PageCanvas::showLayout(std::size_t first, std::size_t last) {
    if (arrange()) {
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
    const QPointF moved = toViewport(place.page, {place.point.x, place.point.y, 0, 0}).topLeft() - fixed;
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

void PageCanvas::draw(QPixmap& pixmap, QPoint from, const PageLayout& page, const QRectF& area) {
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
            draw(picture.pixmap, picture.part.topLeft(), *page,
                 toViewport(index, *changed).translated(-corner));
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
        draw(next, part.topLeft(), *page,
             QRectF(missing.topLeft().toPointF() / pixels, missing.size().toSizeF() / pixels));
    picture.part = part;
    picture.pixmap = std::move(next);
    return changed;
}

// The painter begins at the corner of the page. The area is in logical pixels from there.
void PageCanvas::drawPage(QPainter& painter, const PageLayout& page, const QRectF& area) {
    // Whole device pixels, or else an edge would mix the old picture with the new one.
    const double pixels = devicePixelRatioF();
    const QRectF all = QRectF(area.topLeft() * pixels, area.size() * pixels).toAlignedRect().toRectF();
    const QRectF whole(all.topLeft() / pixels, all.size() / pixels);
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
                const QPointF from = (onPage.topLeft() * pixels).toPoint();
                const QPointF to = (onPage.bottomRight() * pixels).toPoint();
                draw(picture.pixmap, picture.part.topLeft(), *picture.page, {from / pixels, to / pixels});
                viewport()->update(area.adjusted(-1, -1, 1, 1).toAlignedRect());
            }
    }
}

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
        resizing_.reset();
        viewport()->update();
    }
    std::vector<PageRect> selected;
    if (!composition_ && !picture_) // which takes the place of the selection
        selected = geometry.selectionRects(session_.editor().selection(), first, last);
    if (selected != selected_) {
        selected_ = std::move(selected);
        viewport()->update();
    }
    if (const std::optional<PageRect> now = geometry.caretRect(shownCaret()); now != caretRect_) {
        updateCaret();
        caretRect_ = now;
        updateCaret();
    }
}

bool PageCanvas::hasSelection() const {
    const Selection& selection = session_.editor().selection();
    return selection.anchor != selection.head;
}

void PageCanvas::showCaret(bool isScrolling) {
    if (isScrolling || !hasSelection())
        session_.layout().ensureLaidOut(shownCaret().position);
    measure();
    restartBlinking();
    updateMicroFocus();
    if (isScrolling && caretRect_) {
        constexpr int around = 10;
        const auto scroll = [](QScrollBar& bar, int from, int to, int length) {
            if (to > length - around)
                bar.setValue(bar.value() + to - length + around);
            else if (from < around)
                bar.setValue(bar.value() + from - around);
        };
        const QRect area = caretArea();
        scroll(*horizontalScrollBar(), area.left(), area.right(), viewport()->width());
        scroll(*verticalScrollBar(), area.top(), area.bottom(), viewport()->height());
    }
    Q_EMIT viewChanged();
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
        palette().color(hasFocus() ? QPalette::Active : QPalette::Inactive, QPalette::Highlight);
    const auto drawMarks = [&](std::size_t page) {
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
