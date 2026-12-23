#include "platform/qt_text_shaper.h"
#include "platform/shaping_locale.h"

#include <QLocale>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace de;

namespace {

// Expected numbers are in thousandths of the font size, as `hb-shape --no-glyph-names <font file>` of
// HarfBuzz prints them for a font of 1000 units, so they do not come from Qt. Glyph numbers, clusters and
// break offsets must match exactly on every system, positions within a quarter of a point.
constexpr Emu tolerance = emuPerPoint / 4;
constexpr Emu tenPoints = 10 * emuPerPoint;

struct Glyph {
    std::uint32_t id = 0;
    double x = 0, y = 0; // from the left end of its cluster; y downwards
};

// One cluster of a line. The rows of a table go from left to right. A cluster without a glyph shares the one
// of the ligature it belongs to.
struct Row {
    std::uint32_t begin = 0;
    double advance = 0;
    std::vector<Glyph> glyphs = {};
};

struct Run {
    std::u16string family;
    bool rightToLeft = false;
    std::vector<Row> rows = {};
};

const auto ltr = Direction::LeftToRight;
const auto rtl = Direction::RightToLeft;
constexpr std::uint32_t toEnd = 0xFFFFFFFF;

FontRequest font(std::u16string family, Emu size = tenPoints) { return {std::move(family), size}; }

std::vector<StyledSpan> all(FontRequest request) { return {{0, toEnd, std::move(request)}}; }

Emu fromUnits(double units, Emu size = tenPoints) {
    return static_cast<Emu>(units * static_cast<double>(size) / 1000);
}

bool closeTo(Emu a, Emu b) { return std::abs(a - b) <= tolerance; }

std::string ascii(std::u16string_view text) {
    std::string result;
    for (const char16_t c : text)
        result += c < 0x80 ? static_cast<char>(c) : '?';
    return result;
}

std::string print(const LineGlyphs& line) {
    std::ostringstream out;
    out << "width " << line.width << " ascent " << line.ascent << " descent " << line.descent;
    for (const GlyphSpan& span : line.visual) {
        out << "\n  " << ascii(span.font.family) << '/' << ascii(span.font.style)
            << (span.rightToLeft ? " rtl" : " ltr");
        for (std::size_t i = 0; i < span.glyphs.size(); ++i)
            out << ' ' << span.clusters[i] << ':' << span.glyphs[i] << '@' << span.positions[i].x << ','
                << span.positions[i].y;
    }
    return out.str();
}

void checkLine(const LineGlyphs& line, const std::vector<Run>& runs) {
    INFO(print(line));
    REQUIRE(line.visual.size() == runs.size());
    double pen = 0;
    for (std::size_t r = 0; r < runs.size(); ++r) {
        const GlyphSpan& span = line.visual[r];
        CHECK(span.font.family == runs[r].family);
        CHECK(span.font.size == tenPoints);
        CHECK(span.rightToLeft == runs[r].rightToLeft);
        std::size_t i = 0;
        const double left = pen;
        for (const Row& row : runs[r].rows) {
            for (const Glyph& glyph : row.glyphs) {
                REQUIRE(i < span.glyphs.size());
                INFO("glyph " << i << " of run " << r);
                CHECK(span.glyphs[i] == glyph.id);
                CHECK(span.clusters[i] == row.begin);
                CHECK(closeTo(span.positions[i].x, fromUnits(pen + glyph.x)));
                CHECK(closeTo(span.positions[i].y, fromUnits(glyph.y)));
                ++i;
            }
            pen += row.advance;
        }
        CHECK(i == span.glyphs.size());
        CHECK(closeTo(span.advance, fromUnits(pen - left)));
    }
    CHECK(closeTo(line.width, fromUnits(pen)));
}

void checkClusters(std::span<const Cluster> clusters, const std::vector<Run>& runs) {
    std::vector<Row> rows;
    for (const Run& run : runs)
        rows.insert(rows.end(), run.rows.begin(), run.rows.end());
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.begin < b.begin; });
    REQUIRE(clusters.size() == rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        INFO("cluster " << i);
        CHECK(clusters[i].begin == rows[i].begin);
        CHECK(closeTo(clusters[i].advance, fromUnits(rows[i].advance)));
    }
}

// The whole text as one line.
void check(std::u16string_view text, const std::vector<StyledSpan>& spans, Direction base,
           const std::vector<Run>& runs) {
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(text, spans, base);
    checkClusters(shaper->clusters(*shaped), runs);
    checkLine(shaper->line(*shaped, 0, toEnd), runs);
}

std::vector<std::uint32_t> begins(std::span<const Cluster> clusters) {
    std::vector<std::uint32_t> result;
    for (const Cluster& cluster : clusters)
        result.push_back(cluster.begin);
    return result;
}

// The offsets behind which a line may end, and those behind which it must.
using Offsets = std::vector<std::uint32_t>;
std::pair<Offsets, Offsets> breaks(std::u16string_view text) {
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(text, all(font(u"Noto Sans")), ltr);
    const auto clusters = shaper->clusters(*shaped);
    std::pair<Offsets, Offsets> result;
    for (std::size_t i = 0; i < clusters.size(); ++i) {
        const auto end =
            i + 1 < clusters.size() ? clusters[i + 1].begin : static_cast<std::uint32_t>(text.size());
        if (clusters[i].breakAfter == LineBreak::Allowed)
            result.first.push_back(end);
        else if (clusters[i].breakAfter == LineBreak::Mandatory)
            result.second.push_back(end);
    }
    return result;
}

constexpr std::u16string_view mixed =
    u"office e\u0301 \U0001F469\u200D\U0001F469\u200D\U0001F467 \u05E9\u05DC\u05D5\u05DD "
    u"\u05E2\u05D5\u05DC\u05DD 123 \u0645\u0631\u062D\u0628\u0627, \U0001F1EB\U0001F1F7 end ";

} // namespace

TEST_CASE("Arabic letters join, and run from right to left") {
    check(u"\u0645\u0631\u062D\u0628\u0627 \u0628\u0627\u0644\u0639\u0627\u0644\u0645",
          all(font(u"Noto Sans Arabic")), rtl,
          {{u"Noto Sans Arabic",
            true,
            {{12, 562, {{77}}},
             {11, 260, {{72}}},
             {10, 291, {{9}}},
             {9, 521, {{48}}},
             {8, 260, {{72}}},
             {7, 291, {{9}}},
             {6, 269, {{19}, {316, 31, 3}}},
             {5, 260, {{3}}},
             {4, 291, {{9}}},
             {3, 343, {{16}, {316, 94, 3}}},
             {2, 589, {{27}}},
             {1, 356, {{31, -40}}},
             {0, 525, {{79}}}}}});
}

TEST_CASE("Hebrew runs from right to left, with its points on the letter") {
    check(u"\u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD", all(font(u"Noto Sans Hebrew")), rtl,
          {{u"Noto Sans Hebrew",
            true,
            {{8, 684, {{23}}},
             {7, 522, {{55}}},
             {6, 301, {{124}}},
             {5, 593, {{10}}},
             {4, 270, {{106}}},
             {3, 684, {{23}}},
             {2, 291, {{124, -10}}},
             {1, 522, {{55}}},
             {0, 730, {{96}}}}}});
    check(u"\u05E9\u05C1\u05B8\u05DC", all(font(u"Noto Sans Hebrew")), ltr,
          {{u"Noto Sans Hebrew", true, {{3, 522, {{55}}}, {0, 730, {{96}, {100, 539}, {79, 227}}}}}});
}

TEST_CASE("a right-to-left run in a fallback font keeps one cluster for each letter") {
    // Qt's own string indexes give the whole word the offset of its first letter here.
    check(u"ab \u05E9\u05DC\u05D5\u05DD c", all(font(u"Noto Sans")), ltr,
          {{u"Noto Sans", false, {{0, 561, {{68}}}, {1, 615, {{69}}}, {2, 260, {{3}}}}},
           {u"Noto Sans Hebrew",
            true,
            {{6, 684, {{23}}}, {5, 291, {{124, -10}}}, {4, 522, {{55}}}, {3, 730, {{96}}}}},
           {u"Noto Sans", false, {{7, 260, {{3}}}, {8, 480, {{70}}}}}});
}

TEST_CASE("a line that begins with right-to-left text is placed from its left end") {
    // Qt's cursorToX is wrong here.
    const Run word{u"Noto Sans Hebrew",
                   true,
                   {{3, 684, {{23}}}, {2, 291, {{124, -10}}}, {1, 522, {{55}}}, {0, 730, {{96}}}}};
    check(u"\u05E9\u05DC\u05D5\u05DD ab", all(font(u"Noto Sans")), ltr,
          {word, {u"Noto Sans", false, {{4, 260, {{3}}}, {5, 561, {{68}}}, {6, 615, {{69}}}}}});

    // The same as a line of a longer text, and one that begins inside the word.
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(u"\u05E9\u05DC\u05D5\u05DD ab", all(font(u"Noto Sans")), ltr);
    checkLine(shaper->line(*shaped, 0, 4), {word});
    checkLine(shaper->line(*shaped, 2, 4),
              {{u"Noto Sans Hebrew", true, {{3, 684, {{23}}}, {2, 291, {{124, -10}}}}}});
}

TEST_CASE("mixed directions follow the base direction, and numbers keep their order") {
    const std::u16string_view text = u"\u05E9\u05DC 12 ab";
    const auto shaper = makeQtTextShaper();

    const auto left = shaper->shape(text, all(font(u"Noto Sans")), ltr);
    const LineGlyphs line = shaper->line(*left, 0, toEnd);
    INFO(print(line));
    std::vector<std::uint32_t> order;
    for (const GlyphSpan& span : line.visual)
        order.insert(order.end(), span.clusters.begin(), span.clusters.end());
    CHECK(order == std::vector<std::uint32_t>{3, 4, 2, 1, 0, 5, 6, 7});

    // The first line ends before the letters that make the number stand to the left.
    order.clear();
    for (const GlyphSpan& span : shaper->line(*left, 0, 5).visual)
        order.insert(order.end(), span.clusters.begin(), span.clusters.end());
    CHECK(order == std::vector<std::uint32_t>{3, 4, 2, 1, 0});

    const auto right = shaper->shape(text, all(font(u"Noto Sans")), rtl);
    order.clear();
    for (const GlyphSpan& span : shaper->line(*right, 0, toEnd).visual)
        order.insert(order.end(), span.clusters.begin(), span.clusters.end());
    CHECK(order == std::vector<std::uint32_t>{6, 7, 5, 3, 4, 2, 1, 0});

    // Explicit marks nest deeper: a right-to-left part with "ab" and a Hebrew letter inside.
    const auto nested = shaper->shape(u"x\u202Bab \u05D0\u202Cy", all(font(u"Noto Sans")), ltr);
    order.clear();
    for (const GlyphSpan& span : shaper->line(*nested, 0, toEnd).visual)
        order.insert(order.end(), span.clusters.begin(), span.clusters.end());
    CHECK(order == std::vector<std::uint32_t>{0, 5, 4, 2, 3, 7});
}

TEST_CASE("spaces at the end of a line stand at the end of the paragraph's direction") {
    const auto shaper = makeQtTextShaper();
    const std::vector<StyledSpan> spans = all(font(u"Noto Sans"));
    const std::vector<Row> word{{1, 522, {{55}}}, {0, 730, {{96}}}};

    const auto left = shaper->shape(u"\u05E9\u05DC \u05D5", spans, ltr);
    checkLine(shaper->line(*left, 0, 3),
              {{u"Noto Sans Hebrew", true, word}, {u"Noto Sans", false, {{2, 260, {{3}}}}}});

    const auto right = shaper->shape(u"ab \u05D0", spans, rtl);
    checkLine(shaper->line(*right, 0, 3), {{u"Noto Sans", true, {{2, 260, {{3}}}}},
                                           {u"Noto Sans", false, {{0, 561, {{68}}}, {1, 615, {{69}}}}}});
}

TEST_CASE("a ligature is several clusters of equal width") {
    check(u"office", all(font(u"Noto Sans")), ltr,
          {{u"Noto Sans",
            false,
            {{0, 605, {{82}}},
             {1, 946 / 3.0, {{1656}}},
             {2, 946 / 3.0},
             {3, 946 / 3.0},
             {4, 480, {{70}}},
             {5, 564, {{72}}}}}});
}

TEST_CASE("a line that cuts a ligature shows its letters") {
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(u"office", all(font(u"Noto Sans")), ltr);
    checkLine(shaper->line(*shaped, 0, 2), {{u"Noto Sans", false, {{0, 605, {{82}}}, {1, 344, {{73}}}}}});
    checkLine(shaper->line(*shaped, 2, 6),
              {{u"Noto Sans", false, {{2, 301, {{1654}}}, {3, 301}, {4, 480, {{70}}}, {5, 564, {{72}}}}}});
}

TEST_CASE("each cluster has its place on the line, also in a ligature, at a hyphen and without a glyph") {
    const auto shaper = makeQtTextShaper();
    const auto placed = [&](std::u16string_view text, std::uint32_t end) {
        std::string result;
        const LineGlyphs line = shaper->line(*shaper->shape(text, all(font(u"Noto Sans")), ltr), 0, end);
        for (std::size_t i = 0; i < line.clusters.size(); ++i) {
            const PlacedCluster& each = line.clusters[i];
            const Emu right = i + 1 < line.clusters.size() ? line.clusters[i + 1].x : line.width;
            result += std::to_string(each.begin) + (each.rightToLeft ? "<" : ">") +
                      std::to_string((right - each.x) * 1000 / tenPoints) + " ";
        }
        return result;
    };
    CHECK(placed(u"office", toEnd) == "0>605 1>315 2>315 3>315 4>480 5>564 ");
    CHECK(placed(u"ab\u00ADc", toEnd) == "0>561 1>615 2>0 3>480 ");
    CHECK(placed(u"ab\u00ADc", 3) == "0>561 1>615 2>322 ");
    CHECK(placed(u"a\u05D0\u05D1b", toEnd) == "0>561 2<572 1<632 3>615 ");
}

TEST_CASE("combining marks belong to the cluster of their letter") {
    check(u"e\u0301x\u0301\u0323a", all(font(u"Noto Sans")), ltr,
          {{u"Noto Sans",
            false,
            {{0, 564, {{171}}}, {2, 529, {{91}, {2696, 563}, {2665, 535}}}, {5, 561, {{68}}}}}});
}

TEST_CASE("an emoji sequence is one cluster, whatever font shows it") {
    // A woman, a woman and a girl, joined; the flag of France; thumbs up with a skin tone; a heart in color.
    // Qt takes emoji only from color fonts if there is one, so the system chooses the font here.
    const std::u16string_view text = u"a\U0001F469\u200D\U0001F469\u200D\U0001F467\U0001F1EB\U0001F1F7"
                                     u"\U0001F44D\U0001F3FD\u2764\uFE0Fb";
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(text, all(font(u"Noto Sans")), ltr);
    const auto clusters = shaper->clusters(*shaped);
    REQUIRE(begins(clusters) == std::vector<std::uint32_t>{0, 1, 9, 13, 17, 19});
    for (std::size_t i = 1; i < 5; ++i) {
        const LineGlyphs line = shaper->line(*shaped, clusters[i].begin, clusters[i + 1].begin);
        INFO(print(line));
        CHECK(clusters[i].advance > tenPoints / 2);
        CHECK(line.width == clusters[i].advance);
        REQUIRE(!line.visual.empty());
        CHECK(line.visual[0].glyphs[0] != 0);
        CHECK(line.visual[0].font.family != u"Noto Sans");
    }
}

TEST_CASE("a symbol from a fallback font in the middle of a word keeps its place") {
    // Qt's own string indexes give the heart and the "b" the offset of the "a". The font has 2048 units.
    check(u"a\u2764b", all(font(u"Noto Sans")), ltr,
          {{u"Noto Sans", false, {{0, 561, {{68}}}}},
           {u"Noto Emoji", false, {{1, 2600 / 2.048, {{110}}}}},
           {u"Noto Sans", false, {{2, 615, {{69}}}}}});
}

TEST_CASE("kerning counts in the widths, and a break in a kerned pair keeps them") {
    // Without kerning, A is 639 wide.
    check(u"AV", all(font(u"Noto Sans")), ltr, {{u"Noto Sans", false, {{0, 599, {{36}}}, {1, 600, {{57}}}}}});
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(u"AV", all(font(u"Noto Sans")), ltr);
    checkLine(shaper->line(*shaped, 0, 1), {{u"Noto Sans", false, {{0, 599, {{36}}}}}});
    checkLine(shaper->line(*shaped, 1, 2), {{u"Noto Sans", false, {{1, 600, {{57}}}}}});
}

TEST_CASE("without kerning, a pair is as wide as its letters") {
    const auto shaper = makeQtTextShaper();
    const auto widthOf = [&](std::u16string_view text, bool isKerned) {
        FontRequest request = font(u"Noto Sans");
        request.kerning = isKerned;
        return shaper->line(*shaper->shape(text, all(request), ltr), 0, toEnd).width;
    };
    const Emu apart = widthOf(u"A", true) + widthOf(u"V", true);
    CHECK(widthOf(u"AV", true) < apart - tolerance);
    CHECK(std::abs(widthOf(u"AV", false) - apart) <= 2);
    // Two spans that differ only in this are not shaped as one.
    FontRequest off = font(u"Noto Sans");
    off.kerning = false;
    const auto pairs =
        shaper->shape(u"AVAV", std::vector<StyledSpan>{{0, 2, off}, {2, 4, font(u"Noto Sans")}}, ltr);
    CHECK(closeTo(shaper->line(*pairs, 0, 2).width, apart));
    CHECK(closeTo(shaper->line(*pairs, 2, 4).width, widthOf(u"AV", true)));
}

TEST_CASE("stretched text is wider in proportion and as high, and its spacing stays") {
    const auto shaper = makeQtTextShaper();
    // Kerning, a ligature, a mark, a cut ligature with a hyphen, and right to left.
    const std::u16string text = u"AV office e\u0301 of\u00ADfice \u05E9\u05DC\u05D5\u05DD";
    const auto shapedWith = [&](int stretch, Emu spacing) {
        FontRequest request = font(u"Noto Sans");
        request.stretch = stretch;
        return shaper->shape(text, std::vector<StyledSpan>{{0, toEnd, request, spacing}}, ltr);
    };
    for (const int stretch : {50, 200}) {
        CAPTURE(stretch);
        const auto spaced = shapedWith(100, emuPerPoint), wideSpaced = shapedWith(stretch, emuPerPoint);
        const auto before = shaper->clusters(*spaced), after = shaper->clusters(*wideSpaced);
        REQUIRE(before.size() == after.size());
        for (std::size_t i = 0; i < before.size(); ++i) {
            const Emu spacing = before[i].advance > 0 ? emuPerPoint : 0; // not behind what is invisible
            CHECK(std::abs(after[i].advance - ((before[i].advance - spacing) * stretch / 100 + spacing)) < 5);
        }

        const auto plain = shapedWith(100, 0), wide = shapedWith(stretch, 0);
        for (const std::uint32_t end : {toEnd, 16U}) { // behind the soft hyphen
            const LineGlyphs a = shaper->line(*plain, 0, end), b = shaper->line(*wide, 0, end);
            const auto isGrown = [&](Emu x, Emu grown) { return std::abs(grown - x * stretch / 100) < 100; };
            REQUIRE(a.clusters.size() == b.clusters.size());
            for (std::size_t i = 0; i < a.clusters.size(); ++i)
                CHECK(isGrown(a.clusters[i].x, b.clusters[i].x));
            CHECK(b.ascent == a.ascent);
            CHECK(b.descent == a.descent);
            REQUIRE(a.visual.size() == b.visual.size());
            for (std::size_t i = 0; i < a.visual.size(); ++i) {
                CHECK(b.visual[i].font.stretch == stretch);
                CHECK(b.visual[i].glyphs == a.visual[i].glyphs);
                for (std::size_t k = 0; k < a.visual[i].positions.size(); ++k) {
                    CHECK(isGrown(a.visual[i].positions[k].x, b.visual[i].positions[k].x));
                    CHECK(b.visual[i].positions[k].y == a.visual[i].positions[k].y);
                }
            }
        }
    }
}

TEST_CASE("a missing font is replaced, and the text stays visible") {
    // main.cpp names the replacement for this family.
    check(u"abc", all(font(u"Editions Missing Font")), ltr,
          {{u"Noto Serif", false, {{0, 563, {{68}}}, {1, 614, {{69}}}, {2, 492, {{70}}}}}});

    // For any other name the system chooses, so only what holds for each choice is checked. A comma is part
    // of the name, not a list.
    const auto shaper = makeQtTextShaper();
    for (const std::u16string_view family : {u"No Such Font Anywhere", u"", u"No Such Font,Noto Serif"}) {
        const auto shaped = shaper->shape(u"abc", all(font(std::u16string(family))), ltr);
        CHECK(begins(shaper->clusters(*shaped)) == std::vector<std::uint32_t>{0, 1, 2});
        const LineGlyphs line = shaper->line(*shaped, 0, 3);
        CHECK(line.width > 0);
        CHECK(line.ascent > 0);
        std::size_t glyphs = 0;
        for (const GlyphSpan& span : line.visual) {
            glyphs += span.glyphs.size();
            CHECK(std::count(span.glyphs.begin(), span.glyphs.end(), 0U) == 0);
        }
        CHECK(glyphs == 3);
    }

    const auto shown = [&](std::u16string family) {
        return shaper->line(*shaper->shape(u"abc", all(font(std::move(family))), ltr), 0, 3);
    };
    CHECK(shown(u"No Such Font,Noto Serif") == shown(u"No Such Font Anywhere"));
}

TEST_CASE("every range of clusters gives exactly its clusters") {
    const auto shaper = makeQtTextShaper();
    for (const Direction base : {ltr, rtl}) {
        const auto shaped = shaper->shape(mixed, all(font(u"Noto Sans")), base);
        const auto clusters = shaper->clusters(*shaped);
        REQUIRE(begins(clusters) == std::vector<std::uint32_t>{0,  1,  2,  3,  4,  5,  6,  7,  9,  10,
                                                               18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
                                                               28, 29, 30, 31, 32, 33, 34, 35, 36, 37,
                                                               38, 39, 40, 44, 45, 46, 47, 48});
        for (std::size_t from = 0; from < clusters.size(); ++from) {
            for (std::size_t to = from; to <= clusters.size(); ++to) {
                if ((from > 1 && from < 4) || (to > 1 && to < 4))
                    continue; // cuts the ligature, which has its own test
                const std::uint32_t end = to < clusters.size() ? clusters[to].begin : toEnd;
                const LineGlyphs line = shaper->line(*shaped, clusters[from].begin, end);
                Emu width = 0;
                std::vector<std::uint32_t> expected;
                for (std::size_t i = from; i < to; ++i) {
                    width += clusters[i].advance;
                    if (i != 2 && i != 3) // the ligature has one glyph
                        expected.push_back(clusters[i].begin);
                }
                std::vector<std::uint32_t> seen;
                Emu advance = 0;
                for (const GlyphSpan& span : line.visual) {
                    seen.insert(seen.end(), span.clusters.begin(), span.clusters.end());
                    advance += span.advance;
                }
                std::sort(seen.begin(), seen.end());
                seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
                INFO("clusters " << from << " to " << to << ' ' << print(line));
                REQUIRE(seen == expected);
                std::vector<Emu> widths(clusters.size(), -1);
                REQUIRE(line.clusters.size() == to - from);
                for (std::size_t i = 0; i < line.clusters.size(); ++i) {
                    const PlacedCluster& placed = line.clusters[i];
                    const auto at = std::ranges::lower_bound(clusters, placed.begin, {}, &Cluster::begin);
                    const Emu right = i + 1 < line.clusters.size() ? line.clusters[i + 1].x : line.width;
                    widths[static_cast<std::size_t>(at - clusters.begin())] = right - placed.x;
                }
                for (std::size_t i = from; i < to; ++i)
                    REQUIRE(widths[i] == clusters[i].advance);
                REQUIRE(line.width == width);
                REQUIRE(advance == width);
            }
        }
    }
}

TEST_CASE("the glyphs of a line reach to its width") {
    // The width is a sum of advances. This compares it with where the last glyph really stands.
    const std::u16string text = u"The quick brown fox jumps over the lazy dog, AVAToy office";
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(text + u"o", all(font(u"Noto Sans")), ltr);
    const LineGlyphs line = shaper->line(*shaped, 0, toEnd);
    REQUIRE(line.visual.size() == 1);
    const Emu last = line.visual[0].positions.back().x;
    CHECK(std::abs(last + fromUnits(605) - line.width) <= static_cast<Emu>(text.size()));
}

TEST_CASE("line breaks: after spaces and hyphens, never inside a word, and where a newline says so") {
    CHECK(breaks(u"one two-three  four") == std::pair<Offsets, Offsets>{{4, 8, 15}, {}});
    CHECK(breaks(u"a\nb \n") == std::pair<Offsets, Offsets>{{}, {2, 5}});
    CHECK(breaks(u"10\u00A0km (a) \u00ABb\u00BB.") == std::pair<Offsets, Offsets>{{6, 10}, {}});
    CHECK(breaks(u"\u6F22\u5B57\u3002\u6F22") == std::pair<Offsets, Offsets>{{1, 3, 4}, {}});
    CHECK(breaks(u"\u05E9\u05DC \u05D5 e\u0301 x") == std::pair<Offsets, Offsets>{{3, 5, 8}, {}});
    CHECK(breaks(u"co\u00ADop") == std::pair<Offsets, Offsets>{{3}, {}});
    CHECK(breaks(u"\U0001F469\u200D\U0001F469 a") == std::pair<Offsets, Offsets>{{6}, {}});
    CHECK(breaks(u"end ") == std::pair<Offsets, Offsets>{{4}, {}});
}

TEST_CASE("a soft hyphen shows only where a line ends in it") {
    const auto shaper = makeQtTextShaper();
    const auto shaped = shaper->shape(u"ab\u00ADc", all(font(u"Noto Sans")), ltr);
    CHECK(shaper->clusters(*shaped)[2].advance == 0);
    checkLine(shaper->line(*shaped, 0, 4),
              {{u"Noto Sans", false, {{0, 561, {{68}}}, {1, 615, {{69}}}, {2, 0}, {3, 480, {{70}}}}}});
    checkLine(shaper->line(*shaped, 0, 3),
              {{u"Noto Sans", false, {{0, 561, {{68}}}, {1, 615, {{69}}}, {2, 322, {{16}}}}}});

    // In a Hebrew word it stands on the left.
    const auto hebrew = shaper->shape(u"\u05E9\u00AD\u05DC", all(font(u"Noto Sans Hebrew")), ltr);
    const LineGlyphs line = shaper->line(*hebrew, 0, 2);
    REQUIRE(!line.visual.empty());
    CHECK(line.visual.front().clusters.front() == 1);
}

TEST_CASE("a soft hyphen shows also where it stands in a ligature or a kerned pair") {
    const auto shaper = makeQtTextShaper();
    const Row o{0, 605, {{82}}}, f{1, 344, {{73}}};

    const auto between = shaper->shape(u"of\u00ADfice", all(font(u"Noto Sans")), ltr);
    checkClusters(shaper->clusters(*between),
                  {{u"Noto Sans",
                    false,
                    {o, {1, 946 / 3.0}, {2, 0}, {3, 946 / 3.0}, {4, 946 / 3.0}, {5, 480}, {6, 564}}}});
    checkLine(shaper->line(*between, 0, 3), {{u"Noto Sans", false, {o, f, {2, 322, {{16}}}}}});
    checkLine(shaper->line(*between, 0, 2), {{u"Noto Sans", false, {o, f}}});
    checkLine(shaper->line(*between, 2, 3), {{u"Noto Sans", false, {{2, 322, {{16}}}}}});
    checkLine(shaper->line(*between, 3, 5), {{u"Noto Sans", false, {{3, 301, {{1654}}}, {4, 301}}}});

    const auto last = shaper->shape(u"of\u00ADi", all(font(u"Noto Sans")), ltr);
    checkLine(shaper->line(*last, 0, 3), {{u"Noto Sans", false, {o, f, {2, 322, {{16}}}}}});
    checkLine(shaper->line(*last, 3, 4), {{u"Noto Sans", false, {{3, 258, {{76}}}}}});

    const auto kerned = shaper->shape(u"A\u00ADV", all(font(u"Noto Sans")), ltr);
    checkLine(shaper->line(*kerned, 0, 2), {{u"Noto Sans", false, {{0, 599, {{36}}}, {1, 322, {{16}}}}}});
    checkLine(shaper->line(*kerned, 0, 3),
              {{u"Noto Sans", false, {{0, 599, {{36}}}, {1, 0}, {2, 600, {{57}}}}}});
}

TEST_CASE("tabs, line breaks and objects have no width and no glyph") {
    check(u"a\tb\n\uFFFC", all(font(u"Noto Sans")), ltr,
          {{u"Noto Sans", false, {{0, 561, {{68}}}, {1, 0}, {2, 615, {{69}}}, {3, 0}, {4, 0}}}});
}

TEST_CASE("letter spacing is added behind each cluster and stops ligatures") {
    // 0.5 pt is 50 units.
    std::vector<StyledSpan> spans = all(font(u"Noto Sans"));
    spans[0].letterSpacing = emuPerPoint / 2;
    check(u"fie\u0301", spans, ltr,
          {{u"Noto Sans", false, {{0, 394, {{73}}}, {1, 308, {{76}}}, {2, 614, {{171}}}}}});
    spans[0].font.family = u"Noto Sans Hebrew";
    check(u"\u05E9\u05DC", spans, ltr,
          {{u"Noto Sans Hebrew", true, {{1, 572, {{55, 50}}}, {0, 780, {{96, 50}}}}}});
}

TEST_CASE("a size changes every length in proportion, and spans keep their own") {
    const auto shaper = makeQtTextShaper();
    const auto little = shaper->shape(u"AVab", all(font(u"Noto Sans", 8 * emuPerPoint)), ltr);
    const auto large = shaper->shape(u"AVab", all(font(u"Noto Sans", 80 * emuPerPoint)), ltr);
    const Emu tenth = shaper->line(*large, 0, 4).width / 10;
    CHECK(std::abs(shaper->line(*little, 0, 4).width - tenth) <= 4); // 1 EMU for each cluster

    // 10.5 pt, a size that a whole number of pixels cannot give.
    const Emu size = emuPerPoint * 21 / 2;
    const auto spanned = shaper->shape(
        u"aab", std::vector<StyledSpan>{{0, 1, font(u"Noto Sans", size)}, {1, 3, font(u"Noto Serif")}}, ltr);
    const LineGlyphs line = shaper->line(*spanned, 0, 3);
    REQUIRE(line.visual.size() == 2);
    CHECK(line.visual[0].font.size == size);
    CHECK(closeTo(line.visual[0].advance, fromUnits(561, size)));
    CHECK(line.visual[1].font.family == u"Noto Serif");
    CHECK(closeTo(line.visual[1].positions[1].x, fromUnits(561, size) + fromUnits(563)));
    CHECK(line.ascent == shaper->metrics(font(u"Noto Sans", size)).ascent);
    CHECK(shaper->line(*spanned, 1, 3).ascent == shaper->metrics(font(u"Noto Serif")).ascent);
}

TEST_CASE("spans that differ in nothing or in language only are shaped as one") {
    std::vector<StyledSpan> spans{
        {0, 1, font(u"Noto Sans")}, {1, 3, font(u"Noto Sans")}, {3, 6, font(u"Noto Sans")}};
    spans[1].language = "de";
    check(u"AVffi", spans, ltr,
          {{u"Noto Sans",
            false,
            {{0, 599, {{36}}}, {1, 600, {{57}}}, {2, 946 / 3.0, {{1656}}}, {3, 946 / 3.0}, {4, 946 / 3.0}}}});

    // Another spacing, size or weight ends the pair.
    const auto shaper = makeQtTextShaper();
    for (int difference = 0; difference < 3; ++difference) {
        std::vector<StyledSpan> pair{{0, 1, font(u"Noto Sans")}, {1, 2, font(u"Noto Sans")}};
        if (difference == 0)
            pair[1].letterSpacing = 1;
        else if (difference == 1)
            pair[1].font.size += 1;
        else
            pair[1].font.weight = 401;
        CHECK(closeTo(shaper->clusters(*shaper->shape(u"AV", pair, ltr))[0].advance, fromUnits(639)));
    }
}

TEST_CASE("spaces before direction marks at the end of a line stand at its end") {
    const auto shaper = makeQtTextShaper();
    // Rule L1 skips isolate marks as well as the older direction marks, which rule X9 takes out of the text.
    for (const char16_t* text : {u"a\u2067\u05D0 \u2069b", u"a\u202B\u05D0 \u202Cb"}) {
        const auto shaped = shaper->shape(text, all(font(u"Noto Sans")), ltr);
        const auto place = [&](std::uint32_t end, std::uint32_t cluster) {
            const LineGlyphs line = shaper->line(*shaped, 0, end);
            for (const GlyphSpan& span : line.visual)
                for (std::size_t i = 0; i < span.clusters.size(); ++i)
                    if (span.clusters[i] == cluster)
                        return span.positions[i].x;
            return Emu{-1};
        };
        CHECK(place(5, 3) > place(5, 2)); // a, alef, space
        CHECK(place(6, 3) < place(6, 2)); // a, space, alef, b
    }
}

TEST_CASE("a mark or joiner behind a tab or an object takes nothing from the text around it") {
    const auto shaper = makeQtTextShaper();
    const auto plain = shaper->shape(u"To", all(font(u"Noto Sans")), ltr);
    for (const std::u16string silent : {u"\t", u"\n", u"\uFFFC"}) {
        for (const std::u16string mark :
             {u"\u0301", u"\u0301\u0323", u"\u200D", u"\u200C", u"\u20DD", u"\uFE0F", u"\U000E0100",
              u"\U0001D165", u"\U0001D167", u"\U0001F3FD", u"\u200D\u0301",
              // Extending characters that are no marks, a mark that does not extend, and marks that no font
              // has.
              u"\uFF9E", u"\uFF9F", u"\U000E0041", u"\u102B", u"\U0001E8D0", u"\U00011D45"}) {
            const std::u16string text = silent + mark + u"To";
            const auto shaped = shaper->shape(text, all(font(u"Noto Sans")), ltr);
            const auto clusters = shaper->clusters(*shaped);
            const auto alone = shaper->shape(mark, all(font(u"Noto Sans")), ltr);
            const LineGlyphs line = shaper->line(*shaped, 1, clusters[2].begin);
            const LineGlyphs expected = shaper->line(*alone, 0, toEnd);
            INFO("mark U+" << std::hex << static_cast<unsigned>(mark[0]) << '.'
                           << static_cast<unsigned>(mark.back()) << std::dec << " T " << clusters[2].advance
                           << " o " << clusters[3].advance << print(line) << print(expected));
            REQUIRE(clusters.size() == 4);
            CHECK(clusters[0].advance == 0);
            CHECK(clusters[1].advance == expected.width);
            CHECK(line.visual.size() == expected.visual.size());
            for (std::size_t i = 0; i < std::min(line.visual.size(), expected.visual.size()); ++i) {
                CHECK(line.visual[i].glyphs == expected.visual[i].glyphs);
                CHECK(line.visual[i].positions == expected.visual[i].positions);
            }
            CHECK(clusters[2].advance == shaper->clusters(*plain)[0].advance);
            CHECK(clusters[3].advance == shaper->clusters(*plain)[1].advance);
        }
    }
}

TEST_CASE("the metrics come from the font") {
    const auto shaper = makeQtTextShaper();
    const FontMetrics sans = shaper->metrics(font(u"Noto Sans"));
    CHECK(closeTo(sans.ascent, fromUnits(1069)));
    CHECK(closeTo(sans.descent, fromUnits(293)));
    CHECK(closeTo(sans.leading, 0));
    const FontMetrics arabic = shaper->metrics(font(u"Noto Sans Arabic"));
    CHECK(closeTo(arabic.ascent, fromUnits(1374)));
    CHECK(closeTo(arabic.descent, fromUnits(738)));

    // A line is as high as the fonts it really shows.
    const auto shaped = shaper->shape(u"a\u0645", all(font(u"Noto Sans")), ltr);
    CHECK(closeTo(shaper->line(*shaped, 0, 1).ascent, fromUnits(1069)));
    CHECK(closeTo(shaper->line(*shaped, 0, 2).ascent, fromUnits(1374)));
    CHECK(closeTo(shaper->line(*shaped, 0, 2).descent, fromUnits(738)));

    // Without a glyph the font of the text counts, also beside smaller text with glyphs.
    for (const char16_t* text : {u"\t", u"\uFFFC", u"\n"}) {
        const auto alone = shaper->shape(text, all(font(u"Noto Sans Arabic")), ltr);
        const LineGlyphs line = shaper->line(*alone, 0, 1);
        CHECK(line.visual.empty());
        CHECK(closeTo(line.ascent, fromUnits(1374)));
        CHECK(closeTo(line.descent, fromUnits(738)));
    }
    const std::vector<StyledSpan> both{{0, 1, font(u"Noto Sans")}, {1, 2, font(u"Noto Sans Arabic")}};
    const auto beside = shaper->shape(u"a\t", both, ltr);
    CHECK(closeTo(shaper->line(*beside, 0, 1).ascent, fromUnits(1069)));
    CHECK(closeTo(shaper->line(*beside, 0, 2).ascent, fromUnits(1374)));
}

TEST_CASE("the font ID names the face that was used, with a checksum of its head table") {
    // The checksum is 32-bit FNV-1a over the table in the file.
    const auto headChecksum = [](const char* path) {
        std::ifstream file(path, std::ios::binary);
        const std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        const auto number = [&](std::size_t at, std::size_t bytes) {
            std::size_t value = 0;
            for (std::size_t i = 0; i < bytes; ++i)
                value = value * 256 + static_cast<unsigned char>(data.at(at + i));
            return value;
        };
        std::uint32_t sum = 2166136261U;
        for (std::size_t table = 12; table < 12 + 16 * number(4, 2); table += 16)
            if (data.compare(table, 4, "head") == 0)
                for (std::size_t i = 0; i < number(table + 12, 4); ++i)
                    sum = (sum ^ static_cast<unsigned char>(data.at(number(table + 8, 4) + i))) * 16777619U;
        return sum;
    };
    const auto shaper = makeQtTextShaper();
    FontRequest request = font(u"Noto Sans Hebrew");
    const auto regular = shaper->line(*shaper->shape(u"\u05E9", all(request), ltr), 0, 1);
    request.weight = 700;
    const auto bold = shaper->line(*shaper->shape(u"\u05E9", all(request), ltr), 0, 1);
    REQUIRE(regular.visual.size() == 1);
    REQUIRE(bold.visual.size() == 1);
    CHECK(regular.visual[0].font.style == u"Regular");
    CHECK(regular.visual[0].font.headChecksum ==
          headChecksum(DE_FIXTURE_DIR "/fonts/NotoSansHebrew-Regular.ttf"));
    CHECK(bold.visual[0].font.style == u"Bold");
    CHECK(bold.visual[0].font.headChecksum == headChecksum(DE_FIXTURE_DIR "/fonts/NotoSansHebrew-Bold.ttf"));
    CHECK(closeTo(bold.width, fromUnits(787)));
}

TEST_CASE("italic text uses the italic face") {
    FontRequest request = font(u"Noto Sans");
    request.italic = true;
    const auto shaper = makeQtTextShaper();
    const LineGlyphs line = shaper->line(*shaper->shape(u"ab", all(request), ltr), 0, 2);
    REQUIRE(line.visual.size() == 1);
    CHECK(line.visual[0].font.style == u"Italic");
    CHECK(line.visual[0].font.italic);
    CHECK(closeTo(line.width, fromUnits(1147)));
}

TEST_CASE("bold and italic stay visible where the font has no such face") {
    // Noto Serif is loaded in one style only.
    const auto shaper = makeQtTextShaper();
    const FontRequest regular = font(u"Noto Serif");
    FontRequest bold = regular, italic = regular;
    bold.weight = 700;
    italic.italic = true;
    const auto whole = [&](const FontRequest& request) {
        return shaper->line(*shaper->shape(u"aabb", all(request), ltr), 0, 4);
    };
    CHECK(whole(regular).visual.at(0).font.weight == 400);
    CHECK(whole(bold).visual.at(0).font.weight == 700);
    CHECK(!(whole(bold) == whole(regular)));
    CHECK(whole(italic).visual.at(0).font.italic);
    CHECK(!(whole(italic) == whole(regular)));
    for (const FontRequest& half : {bold, italic}) {
        const auto shaped =
            shaper->shape(u"aabb", std::vector<StyledSpan>{{0, 2, regular}, {2, 4, half}}, ltr);
        const LineGlyphs line = shaper->line(*shaped, 0, 4);
        REQUIRE(line.visual.size() == 2);
        CHECK(line.visual[1].clusters == std::vector<std::uint32_t>{2, 3});
        CHECK(line.visual[1].font.weight == half.weight);
        CHECK(line.visual[1].font.italic == half.italic);
    }
}

TEST_CASE("a face has one ID, however its family is written in the document") {
    const auto shaper = makeQtTextShaper();
    const auto id = [&](std::u16string family) {
        const LineGlyphs line = shaper->line(*shaper->shape(u"a", all(font(std::move(family))), ltr), 0, 1);
        return line.visual.at(0).font;
    };
    CHECK(id(u"Noto Sans").family == u"Noto Sans");
    CHECK(id(u"noto sans") == id(u"Noto Sans"));
    CHECK(id(u"NOTO SANS") == id(u"Noto Sans"));
    CHECK(id(u"Editions Missing Font") == id(u"Noto Serif"));
}

TEST_CASE("the user's language settings do not change the shape of text") {
    const QLocale before;
    const auto width = [] {
        const auto shaper = makeQtTextShaper();
        return shaper->line(*shaper->shape(u"\u0431\u0433", all(font(u"Noto Sans")), ltr), 0, 2).width;
    };
    // Serbian has another form of the first letter.
    QLocale::setDefault(QLocale(QLocale::Serbian));
    CHECK(closeTo(width(), fromUnits(1042)));
    CHECK(width() != fromUnits(1035));
    useSameShapingEverywhere();
    CHECK(width() == fromUnits(1035));
    QLocale::setDefault(before);
}

TEST_CASE("two shapers on two threads agree, and each reads the text of the other") {
    struct Result {
        Ref<ShapedText> shaped;
        std::vector<Cluster> clusters;
        LineGlyphs line, part, other;
    };
    const auto work = [](Result& mine) {
        const auto shaper = makeQtTextShaper();
        for (int round = 0; round < 50; ++round) {
            mine.shaped = shaper->shape(mixed, all(font(u"Noto Sans")), ltr);
            const auto clusters = shaper->clusters(*mine.shaped);
            mine.clusters.assign(clusters.begin(), clusters.end());
            mine.line = shaper->line(*mine.shaped, 0, toEnd);
            mine.part = shaper->line(*mine.shaped, 2, 30); // cuts the ligature
        }
    };
    const auto read = [](Result& mine, const Result& theirs) {
        const auto shaper = makeQtTextShaper();
        mine.other = shaper->line(*theirs.shaped, 2, 30);
    };
    Result a, b;
    {
        std::thread first(work, std::ref(a)), second(work, std::ref(b));
        first.join();
        second.join();
    }
    {
        std::thread first(read, std::ref(a), std::cref(b)), second(read, std::ref(b), std::cref(a));
        first.join();
        second.join();
    }
    REQUIRE(!a.clusters.empty());
    CHECK(a.clusters == b.clusters);
    CHECK(a.line == b.line);
    CHECK(a.part == b.part);
    CHECK(a.other == a.part);
    CHECK(b.other == a.part);
    // The main thread reads both, after their threads and shapers are gone.
    CHECK(makeQtTextShaper()->line(*a.shaped, 0, toEnd) == b.line);
}
