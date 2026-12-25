#include "platform/printed_images.h"

#include "platform/image_decoder.h"
#include "platform/image_parts.h"

#include <QPainter>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace de {

PrintedImages::PrintedImages(QPainter& painter, CancelToken cancel)
    : painter_(painter), cancel_(std::move(cancel)) {}

ImageSource::Answer PrintedImages::find(const Image& image, QSize pixels) {
    // Qt packs a picture as a JPEG, or without loss. The painter keeps the hint until this one is drawn.
    const bool isPhoto = hasAt(image.blob.bytes(), 0, "\xFF\xD8\xFF");
    painter_.setRenderHint(QPainter::LosslessImageRendering, !isPhoto);

    // Qt cuts a picture between its pixels only, so one with a crop gets just those of its place.
    // shortcut: of one that is cropped to a tiny part, an edge can be off by half a pixel of its own.
    constexpr std::int64_t most = 40'000'000;
    const bool isExact = image.crop != Crop() && std::int64_t{pixels.width()} * pixels.height() <= most;
    if (!isExact && image.pixelWidth > 0 && image.pixelHeight > 0) {
        const auto bounded = [](int count, std::uint32_t own) {
            return static_cast<int>(std::min(static_cast<std::uint32_t>(count), own));
        };
        pixels = {bounded(pixels.width(), image.pixelWidth), bounded(pixels.height(), image.pixelHeight)};
    }

    const auto [first, last] = kept_.equal_range(image.blob.hash());
    const auto found = std::find_if(first, last, [&](const auto& each) {
        const Kept& kept = each.second;
        return kept.pixels == pixels && kept.isExact == isExact && kept.blob == image.blob;
    });
    if (found != last)
        return {found->second.image, found->second.image.isNull()};

    QImage made = decodeImage(image.blob.bytes(), pixels, cancel_);
    if (isExact && !made.isNull() && made.size() != pixels)
        made = made.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    constexpr qsizetype mostBytes = 268'435'456;
    if (bytes_ + made.sizeInBytes() > mostBytes) {
        kept_.clear();
        bytes_ = 0;
    }
    bytes_ += made.sizeInBytes();
    kept_.emplace(image.blob.hash(), Kept{image.blob, pixels, isExact, made});
    if (made.isNull())
        damaged_.insert(image.blob.hash());
    return {made, made.isNull()};
}

} // namespace de
