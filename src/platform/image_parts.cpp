#include "platform/image_parts.h"

#include <algorithm>
#include <utility>

namespace de {

namespace {

using Bytes = std::span<const std::byte>;
using Parts = std::vector<Bytes>;

// Those of a file from the front to the end. Neighbours are one part.
class Collector {
public:
    explicit Collector(Bytes file) : file_(file) {}

    void add(std::size_t from, std::size_t to) { // as far as the file goes
        to = std::min(to, file_.size());
        if (from >= to)
            return;
        if (!parts_.empty() && end_ == from)
            parts_.back() = file_.subspan(from_, to - from_);
        else
            parts_.push_back(file_.subspan(from_ = from, to - from));
        end_ = to;
    }
    // More than any program makes, and few enough to hold them.
    bool isTorn() const { return parts_.size() > 10'000; }
    Parts take() { return isTorn() ? Parts() : std::move(parts_); }

private:
    Bytes file_;
    Parts parts_;
    std::size_t from_ = 0, end_ = 0; // of the last part
};

// The chunks that a decoder has to know, which begin with a capital letter, and the transparency.
Parts partsOfPng(Bytes bytes) {
    Collector result(bytes);
    result.add(0, 8);
    for (std::size_t at = 8, end = 0; at + 8 <= bytes.size() && !result.isTorn(); at = end) {
        end = at + 12 + numberAt(bytes, at, 4, true);
        const auto first = std::to_integer<unsigned>(bytes[at + 4]);
        if ((first >= 'A' && first <= 'Z') || hasAt(bytes, at + 4, "tRNS"))
            result.add(at, end);
        if (hasAt(bytes, at + 4, "IEND"))
            break;
    }
    return result.take();
}

// Where the packed data of a scan end, at a marker.
std::size_t endOfScan(Bytes bytes, std::size_t at) {
    while (at < bytes.size()) {
        const auto* first =
            static_cast<const std::byte*>(std::memchr(bytes.data() + at, 0xFF, bytes.size() - at));
        if (!first)
            break;
        at = static_cast<std::size_t>(first - bytes.data());
        if (at + 1 >= bytes.size())
            break;
        const auto next = std::to_integer<unsigned>(bytes[at + 1]);
        if (next == 0xFF) // filling, which may stand before each marker
            ++at;
        else if (next == 0 || (next >= 0xD0 && next <= 0xD7))
            at += 2;
        else
            return at;
    }
    return bytes.size();
}

// Tables, frames and scans, and the notes that say what the colors mean and how the camera was held.
Parts partsOfJpeg(Bytes bytes) {
    // Each scan goes over all pixels again, also one without data. Programs make about ten; the picture is
    // all but done after so many.
    constexpr int mostScans = 100;
    Collector result(bytes);
    result.add(0, 2);
    bool isHeld = false;
    int scans = 0;
    for (std::size_t at = 2; at + 4 <= bytes.size() && !result.isTorn();) {
        const auto marker = std::to_integer<unsigned>(bytes[at + 1]);
        if (bytes[at] != std::byte{0xFF} || marker == 0xFF || marker < 0xC0) { // filling, or damage
            ++at;
            continue;
        }
        if (marker == 0xD9 || (marker == 0xDA && ++scans > mostScans)) // what follows can be other pictures
            break;
        if (marker >= 0xD0 && marker <= 0xD8) { // has no content
            at += 2;
            continue;
        }
        std::size_t end = at + 2 + std::max<std::size_t>(numberAt(bytes, at + 2, 2, true), 2);
        const bool isNote = !isHeld && marker == 0xE1 && hasAt(bytes, at + 4, {"Exif\0\0", 6});
        const bool isColors = (marker == 0xE0 && hasAt(bytes, at + 4, {"JFIF\0", 5})) ||
                              (marker == 0xEE && hasAt(bytes, at + 4, "Adobe"));
        isHeld = isHeld || isNote;
        if (marker == 0xDA)
            end = endOfScan(bytes, std::min(end, bytes.size()));
        if (marker <= 0xDD || isNote || isColors)
            result.add(at, end);
        at = end;
    }
    return result.take();
}

// Colors, the first picture, and what is said of its transparency.
Parts partsOfGif(Bytes bytes) {
    static constexpr std::byte end[] = {std::byte{0x3B}};
    const auto colorsAt = [&](std::size_t at) { // how many bytes they take
        const auto flags = std::to_integer<unsigned>(bytes[at]);
        return (flags & 0x80U) != 0 ? std::size_t{3} * (std::size_t{2} << (flags & 7U)) : 0;
    };
    Collector result(bytes);
    constexpr std::size_t header = 13, place = 10;
    std::size_t at = header + (bytes.size() >= header ? colorsAt(10) : 0);
    result.add(0, at);
    bool isDone = false;
    while (!isDone && at + place <= bytes.size() && !result.isTorn()) {
        const std::size_t from = at;
        const bool isTransparency = hasAt(bytes, at, "\x21\xF9");
        isDone = hasAt(bytes, at, "\x2C");
        if (!isDone && !hasAt(bytes, at, "\x21"))
            break;
        at += isDone ? place + colorsAt(at + place - 1) + 1 : 2;
        while (at < bytes.size() && bytes[at] != std::byte{0})
            at += 1 + std::to_integer<std::size_t>(bytes[at]);
        ++at;
        if (isDone || isTransparency)
            result.add(from, at);
    }
    Parts parts = result.take();
    if (isDone && !parts.empty())
        parts.emplace_back(end);
    return parts;
}

} // namespace

std::vector<std::span<const std::byte>> neededParts(std::span<const std::byte> bytes) {
    if (hasAt(bytes, 0, "\x89PNG"))
        return partsOfPng(bytes);
    if (hasAt(bytes, 0, "\xFF\xD8"))
        return partsOfJpeg(bytes);
    if (hasAt(bytes, 0, "GIF"))
        return partsOfGif(bytes);
    // The profile of a BMP is not read, and its colors are 256 at most. In a WebP nothing but the picture is
    // packed, so that no note takes more than it has in the file.
    return {bytes};
}

} // namespace de
