#include "platform/image_decoder.h"
#include "platform/image_parts.h"

#include "support/pictures.h"

#include <QByteArray>
#include <QColorSpace>
#include <QImage>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

// What of a file is handed to the decoders of Qt. The sizes are measured, not the memory.

using namespace de;
using namespace de::test;

namespace {

constexpr QSize anySize(1'000'000, 1'000'000);

// One by one: with insert() of a range, GCC 13 warns of an overflow that there is not.
void append(Bytes& to, std::span<const std::byte> more) { std::ranges::copy(more, std::back_inserter(to)); }

Bytes chunk(const char* type, const Bytes& content) {
    Bytes result(4);
    putBig(result, 0, static_cast<std::uint32_t>(content.size()));
    append(result, bytesOf(type));
    append(result, content);
    result.resize(result.size() + 4);
    putBig(result, result.size() - 4, crcOf(result, 4, result.size() - 4));
    return result;
}
// `size` letters, packed as in a zTXt or an iCCP.
Bytes packed(std::size_t size) {
    Bytes result = bytesOf({'k', 0, 0});
    append(result, bytesOf(qCompress(QByteArray(static_cast<qsizetype>(size), 'a'), 9).sliced(4)));
    return result;
}
// With this behind the first part of a PNG, or behind the first two bytes of a JPEG.
Bytes with(const Bytes& file, std::size_t at, const Bytes& more) {
    const std::span<const std::byte> all(file);
    Bytes result;
    for (const std::span<const std::byte> part : {all.first(at), std::span(more), all.subspan(at)})
        append(result, part);
    return result;
}
Bytes segment(int marker, const Bytes& content) {
    const auto length = static_cast<int>(content.size()) + 2;
    Bytes result = bytesOf({0xFF, marker, length / 256, length % 256});
    append(result, content);
    return result;
}

Bytes neededOf(const Bytes& bytes) {
    Bytes result;
    for (const std::span<const std::byte> part : neededParts(bytes))
        append(result, part);
    return result;
}
bool has(const Bytes& bytes, std::string_view text) {
    return !std::ranges::search(bytes, text, {}, [](std::byte each) {
                return std::to_integer<char>(each);
            }).empty();
}

constexpr std::size_t behindHeader = 33;

} // namespace

TEST_CASE("image parts: a PNG without its texts and its color profile") {
    const Bytes plain = bytesOf(quarters(40, 20), "png");
    Bytes extra;
    for (const char* type : {"zTXt", "iTXt", "tEXt", "iCCP", "eXIf", "abCd"})
        for (int i = 0; i < 4; ++i)
            append(extra, chunk(type, packed(100'000)));
    const Bytes loaded = with(plain, behindHeader, extra);
    const Bytes needed = neededOf(loaded);
    CHECK(needed.size() <= plain.size());
    for (const char* type : {"IHDR", "IDAT", "IEND"})
        CHECK(has(needed, type));
    for (const char* type : {"zTXt", "iTXt", "tEXt", "iCCP", "eXIf", "abCd"})
        CHECK_FALSE(has(needed, type));
    REQUIRE(readImageInfo(loaded).ok());
    CHECK(readImageInfo(loaded).value().width == 40);
    CHECK(decodeImage(loaded, anySize).convertToFormat(QImage::Format_RGB32) == quarters(40, 20));

    QImage glass(8, 8, QImage::Format_Indexed8); // whose transparency has a part of its own
    glass.setColorTable({qRgba(255, 0, 0, 90), qRgb(0, 0, 255)});
    glass.fill(0);
    const Bytes indexed = bytesOf(glass, "png");
    CHECK(has(neededOf(indexed), "tRNS"));
    CHECK(decodeImage(indexed, anySize).pixelColor(1, 1).alpha() == 90);
}

TEST_CASE("image parts: a JPEG without comments, profiles and what is behind its end") {
    for (const bool isCmyk : {false, true}) {
        CAPTURE(isCmyk);
        const QImage picture =
            isCmyk ? quarters(40, 20).convertToFormat(QImage::Format_CMYK8888) : quarters(40, 20);
        const Bytes plain = bytesOf(picture, "jpeg");
        Bytes profile = bytesOf("ICC_PROFILE");
        profile.resize(60'000);
        Bytes note = bytesOf({'E', 'x', 'i', 'f', 0, 0});
        note.resize(60'000);
        Bytes extra;
        for (int i = 0; i < 4; ++i) {
            append(extra, segment(0xE1, note));
            append(extra, segment(0xE2, profile));
            append(extra, segment(0xFE, Bytes(60'000, std::byte{'a'})));
        }
        Bytes loaded = with(plain, 2, extra);
        append(loaded, plain);                                   // as cameras add a small one for the preview
        CHECK(neededOf(loaded).size() <= plain.size() + 60'010); // the first note says how it was held
        CHECK(decodeImage(loaded, anySize) == decodeImage(plain, anySize));
    }
}

TEST_CASE("image parts: a JPEG with filling before its markers") {
    // Any number of FF may stand before a marker, also before those within a scan.
    Bytes plain = bytesOf({0xFF, 0xD8}), filled = plain;
    const auto add = [&](const Bytes& part, int filling) {
        append(plain, part);
        append(filled, Bytes(static_cast<std::size_t>(filling), std::byte{0xFF}));
        append(filled, part);
    };
    Bytes divisors(65, std::byte{1});
    divisors[0] = std::byte{0};
    add(segment(0xDB, divisors), 1);
    add(segment(0xDD, bytesOf({0, 1})), 2); // a restart marker behind each block
    add(segment(0xC0, bytesOf({8, 0, 8, 0, 32, 1, 1, 0x11, 0})), 3);
    for (const int table : {0x00, 0x10}) { // a difference of 7 bits, and the end of a block
        Bytes codes(18);
        codes[0] = static_cast<std::byte>(table);
        codes[1] = std::byte{1};
        codes[17] = table == 0 ? std::byte{7} : std::byte{0};
        add(segment(0xC4, codes), 1);
    }
    const auto block = [](int first) { return bytesOf({first, 0x7F}); };
    add(segment(0xDA, bytesOf({1, 1, 0, 0, 63, 0})), 4);
    add(block(0x40), 0);
    add(bytesOf({0xFF, 0xD0}), 1);
    add(block(0x7F), 0);
    add(bytesOf({0xFF, 0xD1}), 2);
    add(block(0x20), 0);
    add(bytesOf({0xFF, 0xD2}), 5);
    add(block(0x60), 0);
    add(bytesOf({0xFF, 0xD9}), 3);

    const QImage expected = decodeImage(plain, anySize);
    REQUIRE(expected.size() == QSize(32, 8));
    CHECK(expected.pixel(4, 4) != expected.pixel(28, 4));
    CHECK(expected.pixel(12, 4) != expected.pixel(20, 4));
    CHECK(has(neededOf(filled), "\x60\x7F"));
    CHECK(decodeImage(filled, anySize) == expected);
}

TEST_CASE("image parts: a JPEG with very many scans ends after a hundred") {
    const auto bytesWith = [](int scans) { // 64 by 64 grey pixels, all in the first one
        Bytes result = bytesOf({0xFF, 0xD8});
        Bytes divisors(65, std::byte{1});
        divisors[0] = std::byte{0};
        append(result, segment(0xDB, divisors));
        append(result, segment(0xC2, bytesOf({8, 0, 64, 0, 64, 1, 1, 0x11, 0})));
        for (const auto& [table, code] : {std::pair(0x00, 0), std::pair(0x10, 0xE0)}) {
            Bytes codes(18);
            codes[0] = static_cast<std::byte>(table);
            codes[1] = std::byte{1};
            codes[17] = static_cast<std::byte>(code);
            append(result, segment(0xC4, codes));
        }
        append(result, segment(0xDA, bytesOf({1, 1, 0, 0, 0, 0})));
        result.resize(result.size() + 16);
        for (int i = 1; i < scans; ++i) {
            append(result, segment(0xDA, bytesOf({1, 1, 0, 1, 63, 0})));
            result.resize(result.size() + 4);
        }
        append(result, bytesOf({0xFF, 0xD9}));
        return result;
    };
    const auto scansOf = [](const Bytes& bytes) {
        std::size_t result = 0;
        for (std::size_t i = 1; i < bytes.size(); ++i)
            result += bytes[i - 1] == std::byte{0xFF} && bytes[i] == std::byte{0xDA} ? 1U : 0U;
        return result;
    };
    CHECK(scansOf(neededOf(bytesWith(100))) == 100);
    const Bytes many = bytesWith(1000);
    CHECK(scansOf(many) == 1000);
    CHECK(scansOf(neededOf(many)) == 100);
    REQUIRE(readImageInfo(many).ok());
    CHECK(decodeImage(many, anySize).size() == QSize(64, 64)); // shown as far as it goes
    CHECK(decodeImage(many, anySize) == decodeImage(bytesWith(10), anySize));
}

TEST_CASE("image parts: of a GIF only the first picture") {
    const Bytes comment = bytesOf({0x21, 0xFE, 3, 'a', 'b', 'c', 2, 'd', 'e', 0});
    Bytes loaded = animatedGif();
    const Bytes needed = neededOf(with(loaded, 19, comment));
    CHECK(needed.size() == 19 + 10 + 1 + 4 + 1); // colors, place, size of the codes, codes, end
    CHECK(decodeImage(with(loaded, 19, comment), anySize).pixelColor(0, 0) == QColor(Qt::red));
}

TEST_CASE("image parts: what is decoded has only pixels") {
    QImage picture = quarters(40, 20);
    picture.setText("Comment", "a long story");
    picture.setColorSpace(QColorSpace::DisplayP3);
    for (const char* format : {"png", "jpeg"}) {
        CAPTURE(format);
        const QImage image = decodeImage(bytesOf(picture, format), anySize);
        CHECK(image.size() == QSize(40, 20));
        CHECK(image.textKeys().isEmpty());
        CHECK_FALSE(image.colorSpace().isValid());
    }
}

TEST_CASE("image parts: many small ones cost no more than the file") {
    Bytes loaded = bytesOf(quarters(4, 4), "png"), extra;
    const Bytes empty = chunk("abCd", {});
    for (int i = 0; i < 50'000; ++i)
        append(extra, empty);
    loaded = with(loaded, behindHeader, extra);
    CHECK(neededParts(loaded).size() < 10);
    // Between the parts of a picture, each would make two of one.
    Bytes torn = bytesOf(quarters(4, 4), "png");
    Bytes pieces;
    for (int i = 0; i < 50'000; ++i) {
        append(pieces, chunk("IDAT", {}));
        append(pieces, empty);
    }
    torn = with(torn, behindHeader, pieces);
    CHECK(neededParts(torn).empty());
    CHECK_FALSE(readImageInfo(torn).ok());
    CHECK(decodeImage(torn, anySize).isNull());
}

TEST_CASE("image parts: files that end anywhere") {
    Bytes jpeg = bytesOf(quarters(16, 16), "jpeg");
    for (const Bytes& whole :
         {bytesOf(quarters(16, 16), "png"), jpeg, animatedGif(), bytesOf(quarters(16, 16), "bmp")})
        for (std::size_t length = 0; length < whole.size(); ++length) {
            const Bytes cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(length));
            CHECK(neededOf(cut).size() <= cut.size() + 1);
        }
}
