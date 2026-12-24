#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <vector>

namespace de {

// The files of pictures as bytes. No Qt here.

inline bool hasAt(std::span<const std::byte> bytes, std::size_t at, std::string_view text) {
    return bytes.size() >= at + text.size() && std::memcmp(bytes.data() + at, text.data(), text.size()) == 0;
}
// The file must have these bytes.
inline std::uint32_t numberAt(std::span<const std::byte> bytes, std::size_t at, std::size_t length,
                              bool isBig) {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < length; ++i)
        result = (result << 8U) | std::to_integer<std::uint32_t>(bytes[at + (isBig ? i : length - 1 - i)]);
    return result;
}

// What a decoder needs of the file to draw the picture, or the first one of an animation. One behind the
// other, the parts are a file too. The rest never gets to a decoder, because it can cost any amount: the
// texts and the color profile of a PNG are packed, and Qt unpacks and keeps all of them, and the comments of
// a JPEG. (Qt changes no color by a profile, so the picture is the same.) Empty for a file in absurdly many
// parts.
//
// The parts point into `bytes`, except for the end of a GIF. Takes time in proportion to the size of the
// file.
std::vector<std::span<const std::byte>> neededParts(std::span<const std::byte> bytes);

} // namespace de
