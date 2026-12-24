#include "platform/image_store.h"

#include "platform/image_decoder.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <tuple>
#include <utility>

namespace de {

ImageStore::ImageStore(QObject* parent, std::size_t mostBytes) : QObject(parent), mostBytes_(mostBytes) {}

void ImageStore::beginPaint(bool isAhead) {
    ++paint_;
    isAhead_ = isAhead;
    std::erase_if(entries_, [](const auto& each) { return each.second.state == State::Gone; });
}

// With something for the entry itself, so that very many tiny ones have a limit too.
std::size_t ImageStore::costOf(QSize size) {
    return static_cast<std::size_t>(size.width()) * static_cast<std::size_t>(size.height()) * 4 + 4096;
}

QSize ImageStore::sizeFor(const Image& image, QSize pixels) const {
    constexpr std::uint32_t most = 1'000'000;
    if (image.pixelWidth > 0 && image.pixelHeight > 0)
        pixels = pixels.boundedTo({static_cast<int>(std::min(image.pixelWidth, most)),
                                   static_cast<int>(std::min(image.pixelHeight, most))});
    pixels = pixels.boundedTo({static_cast<int>(most), static_cast<int>(most)}).expandedTo({1, 1});
    // Two fit at least.
    const double over = 1.05 * static_cast<double>(costOf(pixels)) / (static_cast<double>(mostBytes_) / 2);
    if (over > 1)
        pixels = (pixels.toSizeF() / std::sqrt(over)).toSize().expandedTo({1, 1});
    return pixels;
}

ImageStore::Entries::iterator ImageStore::exact(const Blob& blob, QSize size) {
    const auto [first, last] = entries_.equal_range(blob.hash());
    const auto found = std::find_if(
        first, last, [&](const auto& each) { return each.second.size == size && each.second.blob == blob; });
    return found == last ? entries_.end() : found;
}

ImageStore::Answer ImageStore::find(const Image& image, QSize pixels) {
    const QSize size = sizeFor(image, pixels);
    auto found = exact(image.blob, size);
    const bool isNew = found == entries_.end();
    if (isNew)
        found = entries_.emplace(image.blob.hash(),
                                 Entry{image.blob, size, 0, ++order_, isAhead_, State::Waiting, {}});
    Entry& entry = found->second;
    entry.paint = paint_;
    entry.isAhead = entry.isAhead && isAhead_;
    if (isNew)
        decodeNext();
    if (entry.state == State::Kept)
        return {entry.image, entry.image.isNull()};
    Answer result;
    const auto [first, last] = entries_.equal_range(image.blob.hash());
    for (auto each = first; each != last; ++each)
        if (each->second.image.width() > result.image.width() && each->second.blob == image.blob)
            result.image = each->second.image;
    return result;
}

// First what is out of sight, then what was used longest ago.
void ImageStore::trim() {
    while (bytes_ > mostBytes_) {
        auto oldest = entries_.end();
        const auto rank = [](const Entry& entry) {
            return std::tuple(!entry.isAhead, entry.paint, entry.order);
        };
        for (auto each = entries_.begin(); each != entries_.end(); ++each)
            if (each->second.state == State::Kept &&
                (oldest == entries_.end() || rank(each->second) < rank(oldest->second)))
                oldest = each;
        if (oldest == entries_.end())
            return;
        bytes_ -= costOf(oldest->second.size);
        oldest->second.image = {};
        oldest->second.state = State::Gone;
        if (oldest->second.paint != paint_)
            entries_.erase(oldest);
    }
}

void ImageStore::dropWaiting(const std::function<bool(const Blob&)>& isNeeded) {
    std::erase_if(entries_, [&](const auto& each) {
        return each.second.state == State::Waiting && !isNeeded(each.second.blob);
    });
}

void ImageStore::decodeNext() {
    if (job_.isRunning())
        return;
    const Entry* next = nullptr;
    const auto isBefore = [](const Entry& a, const Entry& b) {
        return std::tuple(a.isAhead, b.paint, a.order) < std::tuple(b.isAhead, a.paint, b.order);
    };
    for (const auto& [hash, entry] : entries_)
        if (entry.state == State::Waiting && (!next || isBefore(entry, *next)))
            next = &entry;
    if (!next)
        return;
    const auto made = std::make_shared<QImage>();
    job_.start([made, blob = next->blob, size = next->size](
                   const std::stop_token& stop) { *made = decodeImage(blob.bytes(), size, stop); },
               [this, made, blob = next->blob, size = next->size] { finish(blob, size, std::move(*made)); });
}

void ImageStore::finish(const Blob& blob, QSize size, QImage image) {
    if (const auto found = exact(blob, size); found != entries_.end()) { // else nobody needs it any more
        found->second.state = State::Kept;
        found->second.image = std::move(image);
        bytes_ += costOf(size);
        Q_EMIT imageReady(blob);
        trim(); // only now, so that each can be shown once
    }
    decodeNext();
}

} // namespace de
