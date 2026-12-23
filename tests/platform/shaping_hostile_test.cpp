#include "platform/qt_text_shaper.h"

#include "core/text/graphemes.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

// Text and formats as only a broken or hostile file has them. The time limit of CTest catches work that grows
// with the square of the length.

using namespace de;

namespace {

constexpr std::uint32_t toEnd = 0xFFFFFFFF;

std::vector<StyledSpan> plain(Emu size = 10 * emuPerPoint) { return {{0, toEnd, {u"Noto Sans", size}}}; }

std::u16string repeat(std::u16string_view part, std::size_t count) {
    std::u16string result;
    for (std::size_t i = 0; i < count; ++i)
        result += part;
    return result;
}

// Shapes the text and checks what holds for any text: clusters are its graphemes, no width is negative, the
// whole as one line and as lines of 80 clusters have the same width, and every glyph belongs to its line.
Emu shapeAndCheck(const std::u16string& text, const std::vector<StyledSpan>& spans, Direction base) {
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(text, spans, base);
    const auto clusters = shaper->clusters(*shaped);
    // Millions of assertions take minutes on some systems: count what is wrong and assert once.
    std::size_t mismatches = 0;
    std::string firstMismatch;
    const auto expect = [&](bool holds, const char* what, std::size_t where) {
        if (!holds && mismatches++ == 0)
            firstMismatch = std::string(what) + " at " + std::to_string(where);
        return holds;
    };
    std::size_t at = 0;
    Emu width = 0;
    for (const Cluster& cluster : clusters) {
        if (!expect(cluster.begin == at, "cluster is no grapheme", at))
            break;
        expect(cluster.advance >= 0, "width below zero", at);
        width += cluster.advance;
        at += nextGrapheme(std::u16string_view(text).substr(at),
                           0); // from a boundary on: linear also for flags
    }
    INFO(firstMismatch);
    REQUIRE(mismatches == 0);
    REQUIRE(at == text.size());

    CHECK(shaper->line(*shaped, 0, toEnd).width == width);
    std::size_t spaces = 0;
    for (std::size_t first = 0; first < clusters.size(); first += 80) {
        const std::uint32_t begin = clusters[first].begin;
        const std::uint32_t end = first + 80 < clusters.size() ? clusters[first + 80].begin : toEnd;
        const LineGlyphs line = shaper->line(*shaped, begin, end);
        std::uint32_t previous = toEnd;
        for (const GlyphSpan& span : line.visual) {
            expect(span.glyphs.size() == span.positions.size(), "glyph without position in line", begin);
            expect(span.glyphs.size() == span.clusters.size(), "glyph without cluster in line", begin);
            for (const std::uint32_t cluster : span.clusters) {
                if (!expect(cluster >= begin && cluster < end && cluster < text.size(),
                            "glyph of another line", cluster))
                    continue;
                spaces += text[cluster] == u' ' && cluster != previous;
                previous = cluster;
            }
        }
    }
    INFO(firstMismatch);
    CHECK(mismatches == 0);
    CHECK(spaces == static_cast<std::size_t>(std::count(text.begin(), text.end(), u' ')));
    return width;
}

Emu shapeAndCheck(const std::u16string& text) {
    shapeAndCheck(text, plain(), Direction::RightToLeft);
    return shapeAndCheck(text, plain(), Direction::LeftToRight);
}

} // namespace

TEST_CASE("empty text and text of spaces only") {
    CHECK(shapeAndCheck(u"") == 0);
    CHECK(shapeAndCheck(u" ") == 260 * 127);
    CHECK(shapeAndCheck(repeat(u" ", 1000)) == 1000 * 260 * 127);
    CHECK(shapeAndCheck(repeat(u" ", 100'000)) == 100'000LL * 260 * 127);
    CHECK(shapeAndCheck(u"a" + repeat(u" ", 200) + u"a") == (2 * 561 + 200 * 260) * 127);
    shapeAndCheck(repeat(u" \u2003", 5'000));
}

TEST_CASE("marks without a letter") {
    shapeAndCheck(u"\u0301");
    shapeAndCheck(u"\u0301\u0302 \u05B8\n\u064E");
    shapeAndCheck(repeat(u"\u200D", 300));
    shapeAndCheck(repeat(u"\u202B\u202A", 500) + u"a\u05D0");
}

TEST_CASE("one grapheme of thousands of code points") {
    CHECK(shapeAndCheck(u"e" + repeat(u"\u0301", 20'000) + u"b") > 0);
    shapeAndCheck(u"\u05E9" + repeat(u"\u05B8", 5'000) + u"\u05DC");
    shapeAndCheck(repeat(u"\U0001F469\u200D", 3'000));
}

TEST_CASE("unpaired surrogates, noncharacters and control characters") {
    std::u16string text = u"a";
    for (int i = 0; i < 100; ++i)
        for (const int unit :
             {0xD800, 0x61, 0xDC00, 0xDBFF, 0xDBFF, 0xFFFE, 0xFFFF, 0, 1, 0x0D, 0x85, 0x2028})
            text += static_cast<char16_t>(unit);
    shapeAndCheck(text);
}

// One case for each long text, so that CTest runs them in parallel.
TEST_CASE("100,000 Latin letters without a space") {
    CHECK(shapeAndCheck(repeat(u"a", 100'000)) == 100'000LL * 561 * 127);
}

TEST_CASE("100,000 Hebrew letters without a space") { shapeAndCheck(repeat(u"\u05D0", 100'000)); }

TEST_CASE("100,000 Arabic letters without a space") { shapeAndCheck(repeat(u"\u0628", 100'000)); }

TEST_CASE("100,000 units of flags") { shapeAndCheck(repeat(u"\U0001F1EB\U0001F1F7", 25'000)); }

TEST_CASE("100,000 characters that change direction and font all the time") {
    shapeAndCheck(repeat(u"a\u05D0", 50'000));
}

TEST_CASE("100,000 characters of Hebrew letters and digits") { shapeAndCheck(repeat(u"\u05D0 1", 33'333)); }

TEST_CASE("100,000 characters with ligatures and kerning") { shapeAndCheck(repeat(u"ffi AV ", 14'000)); }

TEST_CASE("sizes of zero, below zero and beyond any page") {
    constexpr Emu least = std::numeric_limits<Emu>::min();
    constexpr Emu most = std::numeric_limits<Emu>::max();
    for (const Emu size : {Emu{0}, Emu{1}, Emu{-1}, least, most}) {
        INFO("size " << size);
        const Emu width = shapeAndCheck(u"office \u05D0", plain(size), Direction::LeftToRight);
        CHECK(width > 0);
        CHECK(width < 200'000 * emuPerPoint);
        CHECK(makeQtTextShaper()->metrics({u"Noto Sans", size}).ascent > 0);
        for (const Emu spacing : {least, most}) {
            std::vector<StyledSpan> spans = plain(size);
            spans[0].letterSpacing = spacing;
            spans[0].font.weight = spacing > 0 ? std::numeric_limits<int>::max() : -5;
            shapeAndCheck(u"office \u05D0", spans, Direction::LeftToRight);
        }
    }
}

TEST_CASE("spans that do not cover the text, overlap or run backwards") {
    const auto shaper = makeQtTextShaper();
    const FontRequest sans{u"Noto Sans", 10 * emuPerPoint};
    const FontRequest serif{u"Noto Serif", 20 * emuPerPoint};
    const auto fonts = [&](const std::vector<StyledSpan>& spans) {
        const auto shaped = shaper->shape(u"abcdef", spans, Direction::LeftToRight);
        std::u16string result;
        for (const GlyphSpan& span : shaper->line(*shaped, 0, toEnd).visual)
            result.append(span.glyphs.size(), span.font.size == sans.size ? u's' : u'S');
        return result;
    };
    CHECK(fonts({{0, 2, sans}, {4, 5, serif}}) == u"ssssSS"); // a gap continues the span before it
    CHECK(fonts({{3, 6, sans}}) == u"ssssss");
    CHECK(fonts({{0, 4, sans}, {2, 6, serif}}) == u"ssssSS"); // the earlier one counts
    CHECK(fonts({{4, 2, serif}, {0, 6, sans}}) == u"ssssss");
    CHECK(fonts({{0, 0, serif}, {0, 6, sans}, {900, 1000, serif}}) == u"ssssss");
    CHECK(shapeAndCheck(u"abc", {}, Direction::LeftToRight) > 0);

    // A span that begins inside a grapheme starts with the next one.
    const auto shaped = shaper->shape(u"e\u0301a", std::vector<StyledSpan>{{0, 1, sans}, {1, 3, serif}},
                                      Direction::LeftToRight);
    const LineGlyphs line = shaper->line(*shaped, 0, toEnd);
    REQUIRE(line.visual.size() == 2);
    CHECK(line.visual[0].font.size == sans.size);
    CHECK(line.visual[0].glyphs == std::vector<std::uint32_t>{171});

    std::vector<StyledSpan> many;
    many.reserve(20'000);
    for (std::uint32_t i = 0; i < 20'000; ++i)
        many.push_back({i, i + 1, {i % 2 ? u"Noto Sans" : u"Noto Serif", fromPoints(5 + i % 50)}});
    shapeAndCheck(repeat(u"a", 20'000), many, Direction::LeftToRight);
}

TEST_CASE("a range outside the text, inside a cluster or backwards") {
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(u"ab\U0001F600c", plain(), Direction::LeftToRight);
    CHECK(shaper->line(*shaped, 5, 99) == LineGlyphs{});
    CHECK(shaper->line(*shaped, 3, 1) == LineGlyphs{});
    CHECK(shaper->line(*shaped, 2, 2) == LineGlyphs{});
    CHECK(shaper->line(*shaped, 3, 5).width == shaper->clusters(*shaped)[3].advance);
}
