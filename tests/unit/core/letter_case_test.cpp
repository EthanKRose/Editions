#include "core/text/graphemes.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <random>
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

TEST_CASE("folded text is the same for all cases, and tells where it comes from") {
    CHECK(foldCase(u"Stra\u00DFe").text == u"strasse");
    CHECK(foldCase(u"STRASSE").text == u"strasse");
    CHECK(foldCase(u"\u1E9E").text == u"ss");
    CHECK(foldCase(u"\u03A3\u03C3\u03C2").text == u"\u03C3\u03C3\u03C3");
    CHECK(foldCase(u"\u0130").text == u"i\u0307");
    CHECK(foldCase(u"\U00010400").text == u"\U00010428");
    CHECK(foldCase(u"a\u00DF\U00010400z").origins == std::vector<std::uint32_t>{0, 1, 1, 2, 2, 4, 5});
    CHECK(foldCase(u"").origins == std::vector<std::uint32_t>{0});
    CHECK(foldCase(std::u16string(1, char16_t{0xD800})).text == std::u16string(1, char16_t{0xD800}));
}

TEST_CASE("the breaks of a text are those that the other functions find one by one") {
    const std::vector<std::u16string> pieces{
        u"a",          u"b",          u" ",      u"\t",     u"\n",     u"\uFFFC",
        u"'",          u".",          u"\u2019", u"\u0301", u"\u200D", u"\U0001F469",
        u"\U0001F1E9", u"\U0001F1EA", u"\u05E9", u"\u4E00", u"\r"};
    std::mt19937 random(7); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    for (int i = 0; i < 3000; ++i) {
        std::u16string text;
        for (auto count = random() % 12; count > 0; --count)
            text += pieces[random() % pieces.size()];
        const std::vector<TextBreak> breaks = breaksOf(text);
        REQUIRE(breaks.size() == text.size() + 1);
        for (std::size_t at = 0; at <= text.size(); ++at) {
            const bool isCluster = at == 0 || nextGrapheme(text, at - 1) == at;
            const bool isWord = at == 0 || at == text.size() || wordAt(text, at).begin == at;
            INFO("text " << i << " offset " << at);
            REQUIRE(breaks[at] == (isWord      ? TextBreak::Word
                                   : isCluster ? TextBreak::Grapheme
                                               : TextBreak::None));
        }
    }
}

} // namespace de::test::letter_case
