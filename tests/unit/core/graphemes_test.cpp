#include "core/text/graphemes.h"

#include <catch2/catch_test_macros.hpp>
#include <utf8proc.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using de::nextGrapheme;
using de::prevGrapheme;
using de::wordAt;

namespace {

void appendCodePoint(std::u16string& text, char32_t c) {
    if (c < 0x10000) {
        text += static_cast<char16_t>(c);
        return;
    }
    text += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10U));
    text += static_cast<char16_t>(0xDC00 + ((c - 0x10000) & 0x3FFU));
}

// Every offset, also mid-cluster and mid-pair, must agree with the boundaries (0 and length included).
void checkAgainst(const std::u16string& text, const std::vector<std::size_t>& boundaries) {
    for (std::size_t offset = 0; offset <= text.size(); ++offset) {
        INFO("offset " << offset);
        const auto after = std::upper_bound(boundaries.begin(), boundaries.end(), offset);
        const auto notBefore = std::lower_bound(boundaries.begin(), boundaries.end(), offset);
        REQUIRE(nextGrapheme(text, offset) == (after == boundaries.end() ? text.size() : *after));
        REQUIRE(prevGrapheme(text, offset) == (notBefore == boundaries.begin() ? 0 : *std::prev(notBefore)));
    }
}

// The reference: one pass of utf8proc from the start of the text, so no restart point is involved.
// One rule is SPEC 4.1's and not Unicode's: an inline object (U+FFFC) is always a cluster of its own, and
// nothing before it counts for what follows.
std::vector<std::size_t> boundariesFromStart(const std::vector<char32_t>& codePoints) {
    std::vector<std::size_t> result{0};
    std::size_t offset = 0;
    utf8proc_int32_t state = 0;
    for (std::size_t i = 0; i < codePoints.size(); ++i) {
        if (i > 0) {
            const bool object = codePoints[i - 1] == 0xFFFC || codePoints[i] == 0xFFFC;
            if (utf8proc_grapheme_break_stateful(static_cast<utf8proc_int32_t>(codePoints[i - 1]),
                                                 static_cast<utf8proc_int32_t>(codePoints[i]), &state) ||
                object)
                result.push_back(offset);
            if (object)
                state = 0;
        }
        offset += codePoints[i] < 0x10000 ? 1 : 2;
    }
    if (offset > 0)
        result.push_back(offset);
    return result;
}

} // namespace

TEST_CASE("utf8proc implements the Unicode version of the test file") {
    CHECK(std::string(utf8proc_unicode_version()) == "18.0.0");
}

TEST_CASE("every line of GraphemeBreakTest.txt breaks as Unicode says, forwards and backwards") {
    std::ifstream file(DE_FIXTURE_DIR "/unicode/GraphemeBreakTest.txt");
    REQUIRE(file);
    int cases = 0;
    int number = 0;
    std::string line;
    while (std::getline(file, line)) {
        ++number;
        std::istringstream tokens(line.substr(0, line.find('#')));
        std::u16string text;
        std::vector<std::size_t> boundaries;
        std::string token;
        while (tokens >> token) {
            if (token == "\u00F7") // the division sign: a break
                boundaries.push_back(text.size());
            else if (token != "\u00D7")
                appendCodePoint(text, static_cast<char32_t>(std::stoul(token, nullptr, 16)));
        }
        if (text.empty())
            continue;
        ++cases;
        INFO("line " << number << ": " << line);
        std::vector<std::size_t> forwards{0};
        while (forwards.back() < text.size())
            forwards.push_back(nextGrapheme(text, forwards.back()));
        REQUIRE(forwards == boundaries);
        std::vector<std::size_t> backwards{text.size()};
        while (backwards.back() > 0)
            backwards.push_back(prevGrapheme(text, backwards.back()));
        std::reverse(backwards.begin(), backwards.end());
        REQUIRE(backwards == boundaries);
        checkAgainst(text, boundaries);
    }
    CHECK(cases > 700);
}

TEST_CASE("any offset in random text agrees with a walk from the start") {
    // One or two of each class that a break rule looks at.
    constexpr char32_t alphabet[] = {U'a',    U' ',    U'\r',  U'\n',   0x0301, 0x200D, 0x1F1FA,
                                     0x1F1F8, 0x1F469, 0x2764, 0x1F3FD, 0x0915, 0x0937, 0x094D,
                                     0x093C,  0x0902,  0x0903, 0x0600,  0x1100, 0x1161, 0x11A8,
                                     0xAC00,  0xAC01,  0xFFFC, 0xD800,  0xDC00, 0x0E01, 0x1B05};
    constexpr std::uint32_t seed = 20261221;
    std::mt19937 random(seed); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    for (int round = 0; round < 20000; ++round) {
        std::vector<char32_t> codePoints(random() % 14);
        for (char32_t& c : codePoints)
            c = alphabet[random() % std::size(alphabet)];
        for (std::size_t i = 1; i < codePoints.size(); ++i) // two lone surrogates must not form a pair
            if ((codePoints[i - 1] & ~0x3FFU) == 0xD800 && (codePoints[i] & ~0x3FFU) == 0xDC00)
                codePoints[i] = U'a';
        std::u16string text;
        std::ostringstream shown;
        for (char32_t c : codePoints) {
            appendCodePoint(text, c);
            shown << std::hex << static_cast<std::uint32_t>(c) << ' ';
        }
        INFO("seed " << seed << ", round " << round << ", code points " << shown.str());
        checkAgainst(text, boundariesFromStart(codePoints));
    }
}

TEST_CASE("clusters of the brief") {
    const std::u16string family = u"\U0001F469\u200D\U0001F469\u200D\U0001F467"; // 8 units
    CHECK(nextGrapheme(family, 0) == 8);
    CHECK(prevGrapheme(u"e\u0301", 2) == 0);
    CHECK(nextGrapheme(u"\r\n", 0) == 2);
}

TEST_CASE("an object character is a cluster of its own") {
    const std::u16string text = u"a\uFFFC\uFFFCb";
    CHECK(nextGrapheme(text, 1) == 2);
    CHECK(nextGrapheme(text, 2) == 3);
    CHECK(prevGrapheme(text, 3) == 2);
}

TEST_CASE("nothing joins an object character") {
    CHECK(nextGrapheme(u"\uFFFC\u0301", 0) == 1); // an accent typed after an image
    CHECK(nextGrapheme(u"\uFFFC\u200D", 0) == 1);
    CHECK(nextGrapheme(u"\u0600\uFFFC", 0) == 1); // a prepended mark before it
    CHECK(prevGrapheme(u"a\uFFFC\u0301", 3) == 2);
}

TEST_CASE("an object character stays a range of its own next to a joining mark") {
    CHECK(wordAt(u"ab\uFFFC\u0301", 2).begin == 2);
    CHECK(wordAt(u"ab\uFFFC\u0301", 2).end == 3);
    CHECK(wordAt(u"\u0600\uFFFCab", 1).begin == 1);
    CHECK(wordAt(u"\u0600\uFFFCab", 1).end == 2);
}

TEST_CASE("the ends return themselves and an offset past the end counts as the end") {
    CHECK(nextGrapheme(u"", 0) == 0);
    CHECK(prevGrapheme(u"", 0) == 0);
    CHECK(nextGrapheme(u"ab", 2) == 2);
    CHECK(prevGrapheme(u"ab", 0) == 0);
    CHECK(nextGrapheme(u"ab", 99) == 2);
    CHECK(prevGrapheme(u"ab", 99) == 1);
    CHECK(nextGrapheme(u"ab", std::u16string::npos) == 2);
}

TEST_CASE("walking back through a long paragraph does not become quadratic") {
    // Latin, a Hindi word, a family emoji and a flag. Quadratic work on this would exceed the test timeout.
    const std::u16string part = u"the caf\u00E9 \u0915\u093F\u0924\u093E\u092C \u0915\u094D\u0937 "
                                u"\U0001F469\u200D\U0001F467 \U0001F1FA\U0001F1F8 ";
    std::u16string text;
    for (int i = 0; i < 20000; ++i)
        text += part;
    std::size_t back = 0;
    for (std::size_t at = text.size(); at > 0; at = prevGrapheme(text, at))
        ++back;
    std::size_t forward = 0;
    for (std::size_t at = 0; at < text.size(); at = nextGrapheme(text, at))
        ++forward;
    CHECK(back == forward);
}

namespace {

// The text of the word found at offset.
std::u16string word(const std::u16string& text, std::size_t offset) {
    const de::WordRange range = wordAt(text, offset);
    return text.substr(range.begin, range.end - range.begin);
}

} // namespace

TEST_CASE("a word is found from any offset inside it") {
    for (std::size_t offset = 4; offset < 9; ++offset)
        CHECK(word(u"one three two", offset) == u"three");
}

TEST_CASE("digits and letters and connectors belong to one word") {
    CHECK(word(u"a x1_2024 b", 4) == u"x1_2024");
}

TEST_CASE("spaces between words are a range of their own") { CHECK(word(u"a  \t b", 2) == u"  \t "); }

TEST_CASE("punctuation is a range of its own") {
    CHECK(word(u"wait?!) no", 5) == u"?!)");
    CHECK(word(u"wait?!) no", 0) == u"wait");
}

TEST_CASE("an apostrophe inside a word does not split it") {
    CHECK(word(u"I don't go", 2) == u"don't");
    CHECK(word(u"I don't go", 5) == u"don't");
    CHECK(word(u"I don\u2019t go", 6) == u"don\u2019t");
    CHECK(word(u"'quoted'", 3) == u"quoted");
    CHECK(word(u"'quoted'", 0) == u"'");
}

TEST_CASE("accents and soft hyphens stay inside their word") {
    CHECK(word(u"un cafe\u0301 noir", 7) == u"cafe\u0301"); // from the accent itself
    CHECK(word(u"co\u00ADop", 0) == u"co\u00ADop");
}

TEST_CASE("invisible format characters do not split a word") {
    const std::u16string hebrew = u"\u05E9\u05DC\u200F\u05D5\u05DD"; // a direction mark inside
    for (std::size_t offset = 0; offset < hebrew.size(); ++offset)
        CHECK(word(hebrew, offset) == hebrew);
    CHECK(word(u"ab\u200Ecd", 0) == u"ab\u200Ecd");
    CHECK(word(u"ab\u2060cd", 0) == u"ab\u2060cd"); // word joiner
    CHECK(word(u"ab\uFEFFcd", 0) == u"ab\uFEFFcd");
    CHECK(word(u"don\u2060't", 0) == u"don\u2060't"); // also before an apostrophe
}

TEST_CASE("a letter written as a surrogate pair is part of its word") {
    const std::u16string text = u"a \U0001D400b c"; // mathematical bold capital A
    CHECK(word(text, 2) == u"\U0001D400b");
    CHECK(word(text, 3) == u"\U0001D400b");
}

TEST_CASE("an object character and a line break are each a range of their own") {
    CHECK(word(u"ab\uFFFC\uFFFCcd", 2) == u"\uFFFC");
    CHECK(word(u"ab\uFFFC\uFFFCcd", 3) == u"\uFFFC");
    CHECK(word(u"ab\uFFFC\uFFFCcd", 1) == u"ab");
    CHECK(word(u"a\n\nb", 1) == u"\n");
}

TEST_CASE("a long run of flags is one range, found from any part of it") {
    std::u16string flags;
    for (int i = 0; i < 16000; ++i)
        flags += u"\U0001F1FA\U0001F1F8";
    const std::u16string text = u"ab " + flags + u" cd";
    for (const std::size_t offset : {std::size_t{3}, text.size() / 2, 3 + flags.size() - 1}) {
        INFO("offset " << offset);
        CHECK(wordAt(text, offset).begin == 3);
        CHECK(wordAt(text, offset).end == 3 + flags.size());
    }
}

TEST_CASE("the word ranges of random text cover it once, whatever offset inside one is asked") {
    // Flags, joiners and conjuncts put the places a walk may restart far from the ends of a range.
    constexpr char32_t alphabet[] = {U'a',    U' ',   U'\'',  U'.',   U'\n',  0x0301, 0x200D, 0x1F1FA,
                                     0x1F469, 0x0915, 0x094D, 0x093C, 0x0600, 0xFFFC, 0x200F};
    constexpr std::uint32_t seed = 20261221;
    std::mt19937 random(seed); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    for (int round = 0; round < 20000; ++round) {
        std::u16string text;
        for (auto left = random() % 14; left > 0; --left)
            appendCodePoint(text, alphabet[random() % std::size(alphabet)]);
        INFO("seed " << seed << ", round " << round);
        for (std::size_t begin = 0; begin < text.size();) {
            const de::WordRange range = wordAt(text, begin);
            REQUIRE(range.begin == begin);
            REQUIRE(range.end > begin);
            for (std::size_t offset = begin; offset < range.end; ++offset) {
                REQUIRE(wordAt(text, offset).begin == range.begin);
                REQUIRE(wordAt(text, offset).end == range.end);
            }
            begin = range.end;
        }
    }
}

TEST_CASE("at or past the end the last word is found, and empty text has an empty one") {
    CHECK(word(u"one two", 7) == u"two");
    CHECK(word(u"one two", 99) == u"two");
    CHECK(wordAt(u"", 0).begin == 0);
    CHECK(wordAt(u"", 5).end == 0);
}
