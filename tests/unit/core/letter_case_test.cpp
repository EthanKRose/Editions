#include "core/text/graphemes.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace de::test::letter_case {

namespace {

using Part = UpperText::Part;

std::u16string upper(std::u16string_view text) { return upperCase(text).text; }

std::u16string textOf(char32_t codePoint) {
    if (codePoint < 0x10000)
        return {static_cast<char16_t>(codePoint)};
    const char32_t rest = codePoint - 0x10000;
    return {static_cast<char16_t>(0xD800 + rest / 0x400), static_cast<char16_t>(0xDC00 + rest % 0x400)};
}

} // namespace

TEST_CASE("letters become capitals in all scripts that have them") {
    CHECK(upper(u"Word 12, \u00E9\u00F1\u00FF") == u"WORD 12, \u00C9\u00D1\u0178");
    CHECK(upper(u"\u03B1\u03C2 \u0436 \u0561") == u"\u0391\u03A3 \u0416 \u0531");
    CHECK(upper(u"\U00010428") == u"\U00010400");
    CHECK(upper(u"\u05E9\u4E00\uFFFC\t\n") == u"\u05E9\u4E00\uFFFC\t\n");
    CHECK(upper(u"").empty());
}

TEST_CASE("letters without a capital become several") {
    CHECK(upper(u"stra\u00DFe") == u"STRASSE");
    CHECK(upper(u"\uFB01") == u"FI");
    CHECK(upper(u"\uFB03") == u"FFI");
    CHECK(upper(u"\u0149") == u"\u02BCN");
    CHECK(upper(u"\u01F0") == u"J\u030C");
    CHECK(upper(u"\u0390") == u"\u0399\u0308\u0301");
    CHECK(upper(u"\u1FB3") == u"\u0391\u0399");
    CHECK(upper(u"\u0587") == u"\u0535\u0552");
}

TEST_CASE("capitals stay, and no language has rules of its own") {
    CHECK(upper(u"\u1E9E\u0130I") == u"\u1E9E\u0130I");
    CHECK(upper(u"i\u0131") == u"II");
}

TEST_CASE("the parts say which letters changed, and which became several") {
    CHECK(upperCase(u"Ab c").parts ==
          std::vector<Part>{{1, 1, false}, {1, 1, true}, {1, 1, false}, {1, 1, true}});
    CHECK(upperCase(u"ma\u00DF\u00DFe").parts ==
          std::vector<Part>{{2, 2, true}, {1, 2, true}, {1, 2, true}, {1, 1, true}});
    // A mark is as large as its letter, so that no cluster has two sizes.
    CHECK(upperCase(u"e\u0301E\u0301").parts == std::vector<Part>{{2, 2, true}, {2, 2, false}});
    CHECK(upperCase(u"").parts.empty());
}

TEST_CASE("the parts of every character fit an offset map, and unpaired surrogates stay") {
    for (char32_t each = 0; each < 0x110000; ++each) {
        const std::u16string text = textOf(each);
        const UpperText result = upperCase(text);
        std::uint32_t length = 0, upperLength = 0;
        bool doesFit = true;
        for (const Part& part : result.parts) {
            length += part.length;
            upperLength += part.upperLength;
            doesFit = doesFit && part.length > 0 && (part.length == part.upperLength || part.length == 1);
        }
        const bool isSame = !(each >= 0xD800 && each <= 0xDFFF) || result.text == text;
        if (!doesFit || !isSame || length != text.size() || upperLength != result.text.size())
            FAIL("code point " << static_cast<std::uint32_t>(each));
    }
}

} // namespace de::test::letter_case
