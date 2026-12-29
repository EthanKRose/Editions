#include "core/text/symbol_fonts.h"

#include "layout/page_builder.h"
#include "platform/qt_text_shaper.h"
#include "support/pages.h"

#include <QFontDatabase>
#include <QString>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// The codes U+F020 to U+F0FF of symbol fonts. Windows and macOS have such fonts, so most tests name one that
// no system has a family for.

using namespace de;
using namespace de::test;

namespace {

constexpr std::uint32_t toEnd = 0xFFFFFFFF;

struct Shaped {
    std::vector<Cluster> clusters;
    LineGlyphs line;
    bool operator==(const Shaped&) const = default;
};

// "x" stands for a character in Noto Sans, all others are in the symbol font.
Shaped shaped(std::u16string_view text, const std::u16string& symbolFont = u"SymbolMT") {
    std::vector<StyledSpan> spans;
    spans.reserve(text.size());
    for (std::uint32_t i = 0; i < text.size(); ++i)
        spans.push_back({i, i + 1, {text[i] == u'x' ? u"Noto Sans" : symbolFont, pt(10)}});
    const auto shaper = makeQtTextShaper();
    const auto result = shaper->shape(text, spans, Direction::LeftToRight);
    const auto clusters = shaper->clusters(*result);
    return {{clusters.begin(), clusters.end()}, shaper->line(*result, 0, toEnd)};
}

} // namespace

TEST_CASE("symbols: codes have the Unicode characters of their font") {
    CHECK(shownFor(u"Symbol", u'\uF0B7') == u'\u2022');
    CHECK(shownFor(u"symbol", u'\uF020') == u' ');
    CHECK(shownFor(u"Symbol", u'\uF061') == u'\u03B1');
    CHECK(shownFor(u"Symbol", u'\uF057') == u'\u03A9');
    CHECK(shownFor(u"Symbol", u'\uF0AE') == u'\u2192');
    CHECK(shownFor(u"Symbol", u'\uF0E5') == u'\u2211');
    CHECK(shownFor(u"Symbol", u'\uF0FE') == u'\u23AD');
    CHECK(shownFor(u"Wingdings", u'\uF0A7') == u'\u25AA');
    CHECK(shownFor(u"Wingdings", u'\uF0D8') == u'\u27A2');
    CHECK(shownFor(u"Wingdings", u'\uF0FC') == u'\u2713');
    CHECK(shownFor(u"Wingdings", u'\uF076') == u'\u2756');
    CHECK(shownFor(u"Wingdings", u'\uF0E0') == u'\u2192');

    // Codes without a character, other characters and other fonts stay.
    CHECK(shownFor(u"Symbol", u'\uF080') == u'\uF080');
    CHECK(shownFor(u"Symbol", u'\uF0FF') == u'\uF0FF');
    CHECK(shownFor(u"Symbol", u'\uF01F') == u'\uF01F');
    CHECK(shownFor(u"Symbol", u'\uF100') == u'\uF100');
    CHECK(shownFor(u"Symbol", u'a') == u'a');
    CHECK(shownFor(u"Wingdings", u'\uF021') == u'\uF021');
    CHECK(shownFor(u"Noto Sans", u'\uF0B7') == u'\uF0B7');
    CHECK(shownFor(u"", u'\uF0B7') == u'\uF0B7');
}

TEST_CASE("symbols: text without its symbol font is shaped as the characters it means") {
    CHECK(shaped(u"\uF0B7") == shaped(u"\u2022"));
    CHECK(shaped(u"xx\uF061x\uF0B7\uF062x") == shaped(u"xx\u03B1x\u2022\u03B2x"));
    CHECK(shaped(u"\uF0B7") != shaped(u"\uF0B7", u"Editions Missing Font"));
    // A code for a space has its width everywhere, also where the shaper ends the lines it measures.
    std::u16string codes, characters;
    for (int i = 0; i < 300; ++i) {
        codes += i % 5 < 3 ? u'\uF061' : u'\uF020';
        characters += i % 5 < 3 ? u'\u03B1' : u' ';
    }
    const std::vector<Cluster> found = shaped(codes).clusters, expected = shaped(characters).clusters;
    CHECK(std::ranges::equal(found, expected, {}, &Cluster::advance, &Cluster::advance));
}

TEST_CASE("symbols: a font with a glyph of its own for the code is used") {
    if (!QFontDatabase::hasFamily(QStringLiteral("Wingdings")))
        SKIP("needs Wingdings, which Windows and macOS have");
    const Shaped own = shaped(u"\uF0A7", u"Wingdings");
    REQUIRE(own.line.visual.size() == 1);
    CHECK(own.line.visual[0].font.family == u"Wingdings");
    CHECK(own.line.visual[0].glyphs != std::vector<std::uint32_t>{0});
}

TEST_CASE("symbols: a list label and a run show the bullet, and the document keeps its code") {
    const auto laidOut = [](char16_t bullet) {
        RunProps run;
        run.fontAscii = run.fontHighAnsi = u"SymbolMT";
        run.size = pt(10);
        NumberingLevel level;
        level.format = NumberFormat::Bullet;
        level.text = bullet;
        level.run = ref(run);
        Numbering numbering;
        numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
        numbering.instances = {{{1}, {0}, {}}};
        StyleSheet sheet;
        sheet.defaultRun = ref(run);
        Document document =
            pages(with(only(&ParagraphProps::numbering, NumId{1}), p(std::u16string(1, bullet))));
        document.styles = ref(sheet);
        document.numbering = ref(numbering);
        const auto shaper = makeQtTextShaper();
        return layoutAll(document, computeDerivedData(document), *shaper);
    };
    const auto glyphs = [](const LayoutState& state) {
        std::vector<GlyphSpan> result;
        for (const LinePart& part : state.pages[0]->items[0].fragment->lines[0].line->parts)
            result.insert(result.end(), part.glyphs.visual.begin(), part.glyphs.visual.end());
        return result;
    };
    const LayoutState state = laidOut(u'\uF0B7');
    CHECK(glyphs(state).size() >= 2);
    CHECK(glyphs(state) == glyphs(laidOut(u'\u2022')));
    CHECK(state.pages[0]->items[0].fragment->content->text == u"\uF0B7");
}
