#include "io/base/unicode.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

using namespace std::string_view_literals;

TEST_CASE("text goes from UTF-8 to UTF-16 and back") {
    const std::string_view text = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x91\xA9\xF4\x8F\xBF\xBF\0z"sv;
    CHECK(de::isUtf8(text));
    CHECK(de::toUtf16(text) == u"a\u00E9\u20AC\U0001F469\U0010FFFF\0z"sv);
    CHECK(de::toUtf8(de::toUtf16(text)) == text);
}

TEST_CASE("bytes that are no UTF-8 become U+FFFD") {
    // a lone continuation, overlong forms, a surrogate, past the last character, and a cut off character
    for (const std::string_view bad : {"\x80"sv, "\xC0\xAF"sv, "\xE0\x80\xAF"sv, "\xF0\x80\x80\xAF"sv,
                                       "\xED\xA0\x80"sv, "\xF4\x90\x80\x80"sv, "\xFF"sv, "\xE2\x82"sv}) {
        CAPTURE(bad.size(), static_cast<unsigned char>(bad[0]));
        CHECK_FALSE(de::isUtf8(bad));
        CHECK(de::toUtf16(bad) == std::u16string(bad.size(), u'\uFFFD'));
        CHECK(de::toUtf16("a" + std::string(bad) + "b") ==
              u"a" + std::u16string(bad.size(), u'\uFFFD') + u"b");
    }
}

TEST_CASE("half a surrogate pair becomes U+FFFD in UTF-8") {
    CHECK(de::toUtf8(std::u16string{u'a', char16_t(0xD83D)}) == "a\xEF\xBF\xBD");
    CHECK(de::toUtf8(std::u16string{char16_t(0xDC69), u'a'}) == "\xEF\xBF\xBD"
                                                                "a");
}

TEST_CASE("units are read in both byte orders") {
    constexpr std::array bytes{std::byte{0x20}, std::byte{0xAC}, std::byte{0xD8}, std::byte{0x3D},
                               std::byte{0x41}};
    CHECK(de::unitsOf(bytes, std::endian::big) == std::u16string{0x20AC, 0xD83D, 0xFFFD});
    CHECK(de::unitsOf(bytes, std::endian::little) == std::u16string{0xAC20, 0x3DD8, 0xFFFD});
}
