// The part of PageCanvas that selects pictures as objects, and resizes them with the mouse.
#include "app/image_frame.h"
#include "app/page_canvas.h"
#include "core/commands/images.h"
#include "platform/placed_images.h"

#include <QPainter>
#include <QPalette>

#include <algorithm>
#include <utility>

namespace de {

namespace {

// Smaller, and it could hardly be found again. It is as large as layout takes at most.
constexpr double leastPoints = 5, mostPoints = toPoints(maxLength);

} // namespace

// Those that a click can mean.
std::optional<Position> PageCanvas::pictureAt(QPointF at) const {
    const LayoutState& state = session_.layout().state();
    const Place place = placeAt(at);
    if (place.page >= state.pages.size())
        return {};
    for (const PlacedImage& each : placedImages(*state.pages[place.page])) {
        const Rect& shown = each.shown;
        if (each.at && !each.isRepeated && isHere(place.page, each.region) && place.point.x >= shown.x &&
            place.point.x < shown.x + shown.width && place.point.y >= shown.y &&
            place.point.y < shown.y + shown.height)
            return each.at;
    }
    return {};
}

bool PageCanvas::selectPictureAt(QPointF at) {
    endComposition();
    session_.layout().ensurePage(placeAt(at).page);
    const std::optional<Position> found = pictureAt(at);
    if (!found)
        return false;
    if (edited_)
        edited_->page = placeAt(at).page;
    select(*found, {{found->block, found->offset + 1}, Affinity::Before}, false);
    return true;
}

// The picture that is selected as an object, on the visible pages.
std::optional<PageRect> PageCanvas::findSelectedPicture() const {
    const Editor& editor = session_.editor();
    const std::optional<SelectedImage> selected =
        composition_ ? std::nullopt : selectedImage(editor.document(), editor.selection());
    if (!selected)
        return {};
    const std::vector<Ref<PageLayout>>& pages = session_.layout().state().pages;
    auto [first, last] = visiblePages();
    if (edited_) { // a header is on many
        first = std::max(first, edited_->page);
        last = std::min(last, edited_->page + 1);
    }
    for (std::size_t page = first; page < std::min(last, pages.size()); ++page)
        for (const PlacedImage& each : placedImages(*pages[page]))
            if (each.at == selected->at && !each.isRepeated)
                return PageRect{page, each.rect};
    return {};
}

std::optional<FrameHandle> PageCanvas::handleUnder(QPointF at) const {
    return picture_ ? handleAt(toViewport(picture_->page, picture_->rect), at) : std::nullopt;
}

void PageCanvas::showPointer(QPointF at) {
    if (isPainting())
        return;
    const std::optional<FrameHandle> handle = handleUnder(at);
    viewport()->setCursor(handle                                   ? cursorOf(*handle)
                          : columnBorderAt(at)                     ? Qt::SplitHCursor
                          : pictureAt(at) || cellBesidePointer(at) ? Qt::ArrowCursor
                                                                   : Qt::IBeamCursor);
}

bool PageCanvas::startResizing(QPointF at) {
    const std::optional<FrameHandle> handle = handleUnder(at);
    if (handle && picture_)
        resizing_ = Resizing{*handle, onPage(picture_->page, at), {}, *picture_};
    return handle.has_value();
}

void PageCanvas::resizeTo(QPointF at) {
    pointer_ = at;
    if (!resizing_ || !picture_) // which can be out of sight
        return;
    resizing_->moved = onPage(picture_->page, at) - resizing_->from;
    viewport()->update();
}

QSizeF PageCanvas::newSize(const PageRect& picture, const Resizing& pull) const {
    const QSizeF size(toPoints(picture.rect.width), toPoints(picture.rect.height));
    return resized(size, pull.handle, pull.moved, leastPoints, mostPoints);
}

void PageCanvas::finishResizing() {
    const std::optional<Resizing> pull = std::exchange(resizing_, {});
    const Editor& editor = session_.editor();
    const std::optional<SelectedImage> old = selectedImage(editor.document(), editor.selection());
    if (!pull || !picture_ || !old || pull->moved.isNull())
        return;
    viewport()->update(); // without the outline, also if the size is as before
    const QSizeF size = newSize(*picture_, *pull);
    // A side that did not move keeps its length exactly.
    const auto length = [](double points) { return std::max<Emu>(fromPoints(points), 1); };
    const Emu width = pull->handle.across == 0 ? old->image->width : length(size.width());
    const Emu height = pull->handle.down == 0 ? old->image->height : length(size.height());
    run([&](const EditContext& context) { return resizeImage(context, width, height); }, caret().affinity);
}

void PageCanvas::drawPictureFrame(QPainter& painter) {
    if (!picture_)
        return;
    const QRectF frame = toViewport(picture_->page, picture_->rect);
    const QColor color = palette().color(QPalette::Active, QPalette::Highlight).darker(130);
    drawImageFrame(painter, frame, color);
    if (resizing_ && !resizing_->moved.isNull())
        drawOutline(painter, resized(frame, resizing_->handle, newSize(*picture_, *resizing_) * scale()),
                    color);
}

} // namespace de
