#include "layout/geometry.h"

#include "layout/page_builder.h"
#include "platform/qt_text_shaper.h"
#include "support/carets.h"
#include "support/pages.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <random>
#include <string>
#include <string_view>

// Carets with real fonts: ligatures, marks, joined letters and the bidirectional algorithm of Qt.

using namespace de;
using namespace de::test;

namespace {

LayoutState laidOut(Document document) {
    StyleSheet sheet;
    RunProps run;
    run.fontAscii = run.fontHighAnsi = u"Noto Sans";
    run.fontComplex = u"Noto Sans Hebrew";
    run.size = run.sizeComplex = pt(11);
    sheet.defaultRun = ref(run);
    document.styles = ref(sheet);
    const auto shaper = makeQtTextShaper();
    return layoutAll(document, computeDerivedData(document), *shaper);
}

} // namespace

TEST_CASE("carets in a ligature, and in accents, emoji and Arabic, stand at each grapheme") {
    for (const bool isRight : {false, true}) {
        const ParagraphProps props = only(&ParagraphProps::rightToLeft, isRight);
        for (const std::u16string text :
             {u"office affords waffles",
              u"e\u0301x\u0301\u0323a \U0001F469\u200D\U0001F469\u200D\U0001F467 z",
              u"\u05E9\u05DC\u05D5\u05DD Editions 2026 \u05D6\u05D4\u05D5 (\u05DE\u05E2) ab.",
              u"see \u0645\u0631\u062D\u0628\u0627 \u0661\u0662 12, \u05E9\u05B8\u05DC\u05D5\u05DD!",
              u"ex\u00ADtra\u00ADordi\u00ADnary so\u200Bft \u200F\u05D0\u200E"}) {
            const LayoutState state = laidOut(pages(with(props, p(text)), with(props, p(text))));
            checkClicks(state);
            checkArrows(state, isRight);
        }
    }
    const LayoutState state = laidOut(pages(p(u"office")));
    const Geometry geometry(state);
    Emu before = 0;
    for (std::uint32_t i = 0; i <= 6; ++i) {
        const Rect shown = found(geometry.caretRect({{{1}, i}})).rect;
        CHECK((i == 0 || shown.x - before > pt(2))); // each letter has its own width, also in the ligature
        CHECK(found(geometry.hitTest(0, {shown.x, shown.y})).position.offset == i);
        before = shown.x;
    }
}

TEST_CASE("spaces that hang over the end of a line do so with real fonts too") {
    for (const bool isRight : {false, true}) {
        std::u16string text(62, u' ');
        text.front() = text.back() = isRight ? u'\u05D0' : u'a';
        const LayoutState state = laidOut(pages(with(only(&ParagraphProps::rightToLeft, isRight), p(text))));
        const Geometry geometry(state);
        REQUIRE(state.pages[0]->items[0].fragment->lines.size() == 2);
        const Emu edge = isRight ? pt(10) : pt(110);
        CHECK(found(geometry.caretRect({{{1}, 61}, Affinity::Before})).rect.x == edge);
        for (const PageRect& each : geometry.selectionRects({{{1}, 0}, {{1}, 62}})) {
            CHECK(each.rect.x >= pt(10));
            CHECK(each.rect.x + each.rect.width <= pt(110));
        }
        checkClicks(state);
        checkArrows(state, isRight);
    }
}

TEST_CASE("random mixed text with real fonts") {
    std::mt19937 random(11); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    constexpr std::u16string_view pieces[] = {
        u"ab", u"ffi", u" ", u" ",  u"\u05D0\u05D1", u"\u05D2",  u"12", u"3.5",
        u"-",  u"(",   u")", u"\n", u"\u0645\u0631", u"e\u0301", u"\t", u"\u0661"};
    for (int round = 0; round < 100; ++round) {
        std::u16string text;
        for (std::size_t count = random() % 50; count > 0; --count)
            text += pieces[random() % std::size(pieces)];
        INFO("round " << round);
        const bool isRight = round % 2 != 0;
        const LayoutState state = laidOut(pages(with(only(&ParagraphProps::rightToLeft, isRight), p(text))));
        checkClicks(state);
        checkArrows(state, isRight);
    }
}
