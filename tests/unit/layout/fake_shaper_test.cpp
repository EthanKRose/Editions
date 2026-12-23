#include "support/fake_shaper.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace de;
using de::test::FakeShaper;

namespace {

constexpr Emu pt = emuPerPoint;

// The first code unit of each glyph from left to right.
std::u16string shown(std::u16string_view text, Direction base, std::uint32_t begin = 0,
                     std::uint32_t end = 1000) {
    FakeShaper shaper;
    const std::vector<StyledSpan> spans{{0, 1000, {u"Any", 10 * pt}}};
    std::u16string result;
    for (const GlyphSpan& span : shaper.line(*shaper.shape(text, spans, base), begin, end).visual)
        for (const std::uint32_t glyph : span.glyphs)
            result += static_cast<char16_t>(glyph);
    return result;
}

} // namespace

TEST_CASE("fake shaper: every grapheme is half the font size wide, and lines break after spaces") {
    FakeShaper shaper;
    const std::vector<StyledSpan> spans{{0, 3, {u"Any", 10 * pt}}, {3, 9, {u"Any", 20 * pt}, pt}};
    const auto shaped = shaper.shape(u"e\u0301  b\n\tc", spans, Direction::LeftToRight);
    const auto clusters = shaper.clusters(*shaped);
    const std::vector<Cluster> expected{{0, 5 * pt, LineBreak::None},     {2, 5 * pt, LineBreak::None},
                                        {3, 11 * pt, LineBreak::Allowed}, {4, 11 * pt, LineBreak::None},
                                        {5, 0, LineBreak::Mandatory},     {6, 0, LineBreak::None},
                                        {7, 11 * pt, LineBreak::None}};
    CHECK(std::vector<Cluster>(clusters.begin(), clusters.end()) == expected);

    const LineGlyphs line = shaper.line(*shaped, 2, 5);
    CHECK(line.width == 27 * pt);
    CHECK(line.ascent == 16 * pt);
    CHECK(line.descent == 4 * pt);
    REQUIRE(line.visual.size() == 2);
    CHECK(line.visual[1].positions == std::vector<Point>{{5 * pt, 0}, {16 * pt, 0}});
    CHECK(line.visual[1].clusters == std::vector<std::uint32_t>{3, 4});
    CHECK(line.visual[1].advance == 22 * pt);
    CHECK(shaper.metrics({u"Any", 10 * pt}) == FontMetrics{8 * pt, 2 * pt, 0});
    CHECK(shaper.line(*shaper.shape(u"", {}, Direction::LeftToRight), 0, 0) == LineGlyphs{});
}

TEST_CASE("fake shaper: Hebrew runs right to left, also as part of a line") {
    // Alef, bet, gimel. The expected orders follow the Unicode bidirectional algorithm.
    const auto ltr = Direction::LeftToRight;
    const auto rtl = Direction::RightToLeft;
    CHECK(shown(u"ab \u05D0\u05D1\u05D2 cd", ltr) == u"ab \u05D2\u05D1\u05D0 cd");
    CHECK(shown(u"ab \u05D0\u05D1\u05D2 cd", rtl) == u"cd \u05D2\u05D1\u05D0 ab");
    CHECK(shown(u"\u05D0\u05D1 12 c", ltr) == u"12 \u05D1\u05D0 c");
    CHECK(shown(u"a \u05D0\u05D1 \u05D2 b", ltr, 0, 5) == u"a \u05D1\u05D0 ");
    CHECK(shown(u"\u05D0\u05D1 ", rtl) == u" \u05D1\u05D0");
    CHECK(shown(u"a. \u05D0 12.", rtl) == u".12 \u05D0 .a");
}

// The timeout of the tests catches a quadratic walk.
TEST_CASE("fake shaper: 100,000 units of flags") {
    std::u16string text;
    for (int i = 0; i < 25'000; ++i)
        text += u"\U0001F1EB\U0001F1F7";
    FakeShaper shaper;
    const auto shaped = shaper.shape(text, {}, Direction::LeftToRight);
    const auto clusters = shaper.clusters(*shaped);
    REQUIRE(clusters.size() == 25'000);
    CHECK(clusters[1].begin == 4);
    CHECK(clusters.back().begin == text.size() - 4);
}
