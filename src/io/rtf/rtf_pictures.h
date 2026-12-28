#pragma once

#include "core/model/inline.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Internal to src/io/rtf.

enum class RtfPictureKind : std::uint8_t { Other, Png, Jpeg };

// By their first bytes, whatever the file calls them.
RtfPictureKind pictureKindOf(std::span<const std::byte> bytes);

// The size in pixels that the header of a PNG or JPEG file says. Nothing is decoded.
struct RtfPixels {
    std::uint32_t width = 0, height = 0;
};
std::optional<RtfPixels> pixelsOf(std::span<const std::byte> bytes);

// A \pict while it is read.
struct RtfPicture {
    std::vector<std::byte> bytes;
    std::optional<unsigned> half; // the first digit of a byte
    int goalWidth = 0, goalHeight = 0, scaleX = 100, scaleY = 100;
    int cropLeft = 0, cropRight = 0, cropTop = 0, cropBottom = 0; // twips, all but the percentages
    std::u16string altText;

    void addDigits(std::string_view digits);
};

// Nothing if it is no picture that the model takes.
std::optional<Image> imageOf(RtfPicture&& picture);

} // namespace de
