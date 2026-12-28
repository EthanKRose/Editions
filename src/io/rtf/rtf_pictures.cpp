#include "io/rtf/rtf_pictures.h"

#include "core/commands/table_grid.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <tuple>
#include <utility>

namespace de {

namespace {

bool startsWith(std::span<const std::byte> bytes, std::string_view start) {
    return bytes.size() >= start.size() && std::memcmp(bytes.data(), start.data(), start.size()) == 0;
}

std::uint32_t bigNumber(std::span<const std::byte> bytes, std::size_t at, std::size_t length) {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < length; ++i)
        result = (result << 8U) | std::to_integer<std::uint32_t>(bytes[at + i]);
    return result;
}

std::optional<RtfPixels> pixelsOfJpeg(std::span<const std::byte> bytes) {
    for (std::size_t at = 2; at + 9 <= bytes.size();) {
        if (bytes[at] != std::byte{0xFF})
            return {};
        const auto marker = std::to_integer<unsigned>(bytes[at + 1]);
        if (marker == 0xFF) { // to fill up
            ++at;
            continue;
        }
        const bool isFrame =
            marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (isFrame)
            return RtfPixels{bigNumber(bytes, at + 7, 2), bigNumber(bytes, at + 5, 2)};
        at += 2 + std::size_t{bigNumber(bytes, at + 2, 2)};
    }
    return {};
}

} // namespace

RtfPictureKind pictureKindOf(std::span<const std::byte> bytes) {
    if (startsWith(bytes, "\x89PNG\r\n\x1A\n"))
        return RtfPictureKind::Png;
    return startsWith(bytes, "\xFF\xD8\xFF") ? RtfPictureKind::Jpeg : RtfPictureKind::Other;
}

std::optional<RtfPixels> pixelsOf(std::span<const std::byte> bytes) {
    const RtfPictureKind kind = pictureKindOf(bytes);
    std::optional<RtfPixels> result;
    if (kind == RtfPictureKind::Png && bytes.size() >= 24)
        result = RtfPixels{bigNumber(bytes, 16, 4), bigNumber(bytes, 20, 4)};
    else if (kind == RtfPictureKind::Jpeg)
        result = pixelsOfJpeg(bytes);
    return result && result->width > 0 && result->height > 0 ? result : std::nullopt;
}

void RtfPicture::addDigits(std::string_view digits) {
    for (const char each : digits) {
        unsigned value = 0;
        if (each >= '0' && each <= '9')
            value = static_cast<unsigned>(each - '0');
        else if (each >= 'a' && each <= 'f')
            value = static_cast<unsigned>(each - 'a') + 10;
        else if (each >= 'A' && each <= 'F')
            value = static_cast<unsigned>(each - 'A') + 10;
        else
            continue;
        if (half)
            bytes.push_back(static_cast<std::byte>(half.value_or(0) * 16 + value));
        half = half ? std::nullopt : std::optional(value);
    }
}

std::optional<Image> imageOf(RtfPicture&& picture) {
    if (pictureKindOf(picture.bytes) == RtfPictureKind::Other)
        return {};
    constexpr int pixel = 15, inch = 1440; // twips
    constexpr std::int64_t whole = 100'000;
    Image result;
    const std::optional<RtfPixels> pixels = pixelsOf(picture.bytes);
    if (pixels) {
        result.pixelWidth = pixels->width;
        result.pixelHeight = pixels->height;
    }
    struct Direction {
        std::int64_t goal, scale, first, last;
    };
    // The size on the page and what is cut off, of the goal in 100,000ths.
    const auto measure = [&](Direction said, std::uint32_t count) {
        if (said.goal <= 0)
            said.goal = pixels ? std::int64_t{count} * pixel : inch;
        const auto cut = [&](std::int64_t twips) {
            return static_cast<std::int32_t>(
                std::clamp(twips * whole / said.goal, std::int64_t{-10} * whole, std::int64_t{10} * whole));
        };
        const std::int64_t twips = (said.goal - said.first - said.last) * said.scale / 100;
        const Emu shown = fromTwips(std::clamp<std::int64_t>(twips, 1, maxSaneWidth / emuPerTwip));
        return std::tuple(shown, cut(said.first), cut(said.last));
    };
    std::tie(result.width, result.crop.left, result.crop.right) =
        measure({picture.goalWidth, picture.scaleX, picture.cropLeft, picture.cropRight}, result.pixelWidth);
    std::tie(result.height, result.crop.top, result.crop.bottom) = measure(
        {picture.goalHeight, picture.scaleY, picture.cropTop, picture.cropBottom}, result.pixelHeight);
    result.altText = legalText(picture.altText);
    result.blob = Blob(std::move(picture.bytes));
    return result;
}

} // namespace de
