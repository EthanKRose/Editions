#include "platform/qt_text_shaper.h"
#include "support/fields.h"
#include "support/golden.h"
#include "support/layout.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Lines with real fonts: break offsets exact, positions within a quarter of a point.

using namespace de;
using namespace de::test;

namespace {

constexpr Emu tolerance = emuPerPoint / 4;

// The paragraph in 11 point Noto Sans, kerned: without a limit for it a document has none.
Document inNoto(Paragraph paragraph) {
    Document result = doc(std::move(paragraph));
    StyleSheet sheet;
    RunProps run;
    run.fontAscii = run.fontHighAnsi = run.fontEastAsia = u"Noto Sans";
    run.fontComplex = u"Noto Sans Hebrew";
    run.size = run.sizeComplex = pt(11);
    run.kerningFrom = pt(1);
    sheet.defaultRun = ref(run);
    result.styles = ref(sheet);
    return result;
}

} // namespace

TEST_CASE("golden lines with real fonts") {
    const auto shaper = makeQtTextShaper();
    std::string json = "{";
    const auto add = [&](const std::string& name, const ParagraphProps& props, Paragraph paragraph) {
        const Broken shown = broken(inNoto(with(props, std::move(paragraph))), *shaper, pt(160));
        json += json.size() > 1 ? ",\n  \"" : "\n  \"";
        json += name + "\": " + golden::toJson(shown.layout, shown.content);
    };
    const std::u16string text = u"The quick brown fox jumps over the lazy dog, and an office affords "
                                u"extra\u00ADordinary\u00ADly fine waffles.";
    add("plain", {}, p(text));
    add("justified", only(&ParagraphProps::alignment, Alignment::Justify), p(text));
    add("mixed directions", only(&ParagraphProps::rightToLeft, true),
        p(u"\u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD Editions 2026 \u05D6\u05D4\u05D5 "
          u"\u05DE\u05E2\u05D1\u05D3 \u05EA\u05DE\u05DC\u05D9\u05DC\u05D9\u05DD."));
    add("tabs", only(&ParagraphProps::tabs, std::vector<TabStop>{{pt(160), TabKind::End, TabLeader::Dot}}),
        p(u"Chapter one\t17"));
    add("sizes", {}, p({r(u"Large", only(&RunProps::size, pt(20))), r(u" and "), r(u"2", [] {
                            RunProps props = only(&RunProps::verticalPosition, VerticalPosition::Superscript);
                            return props;
                        }())}));
    golden::check("qt-lines", json + "\n}\n", tolerance);
}

TEST_CASE("a justified line with real fonts ends where the region ends") {
    const auto shaper = makeQtTextShaper();
    ParagraphProps props = only(&ParagraphProps::alignment, Alignment::Justify);
    const Broken shown =
        broken(inNoto(with(props, p(u"The quick brown fox jumps over the lazy dog, again and again"))),
               *shaper, pt(160));
    REQUIRE(shown.layout.lines.size() > 2);
    // The space at the end reaches over it with its own width.
    const Broken space = broken(inNoto(p(u" ")), *shaper, pt(160));
    const LinePart& first = shown.layout.lines[0]->parts.at(0);
    CHECK(first.width == pt(160) + space.layout.lines[0]->parts.at(0).width);
}

TEST_CASE("lines stay in all widths that they are said to stay in, also before a break behind a space") {
    const auto shaper = makeQtTextShaper();
    for (const char16_t* text :
         {u"aaa ( \nccc", u"das ist \u201Egut\u201C \nccc", u"dit \u00AB \u2028ccc", u"aaa bbb \nccc"}) {
        const Document document = inNoto(p(text));
        for (int half = 16; half < 120; ++half) {
            const ParagraphLayout made = broken(document, *shaper, pt(half * 0.5)).layout;
            INFO("half points: " << half);
            REQUIRE(startsOf(broken(document, *shaper, made.leastWidth).layout) == startsOf(made));
            REQUIRE(startsOf(broken(document, *shaper, made.mostWidth).layout) == startsOf(made));
        }
    }
}

TEST_CASE("a line that a soft hyphen makes too long ends one word earlier") {
    const auto shaper = makeQtTextShaper();
    const Paragraph paragraph = p(u"some ex\u00ADtra");
    const Emu upTo = broken(inNoto(p(u"some ex")), *shaper, pt(500)).layout.lines[0]->parts.at(0).width;
    const Emu hyphen = broken(inNoto(p(u"-")), *shaper, pt(500)).layout.lines[0]->parts.at(0).width;
    const auto starts = [&](Emu width) { return startsOf(broken(inNoto(paragraph), *shaper, width).layout); };
    using Starts = std::vector<std::uint32_t>;
    CHECK(starts(upTo + hyphen + 100) == Starts{0, 8, 11});
    CHECK(starts(upTo + hyphen - 100) == Starts{0, 5, 11});
    // Nothing before it: the text goes as far as it can.
    const Emu word = broken(inNoto(p(u"extr")), *shaper, pt(500)).layout.lines[0]->parts.at(0).width;
    const Broken lone = broken(inNoto(p(u"extr\u00ADaaaa")), *shaper, word + 100);
    CHECK(startsOf(lone.layout).at(1) == 4);
    // Very many of them, of which none fits.
    const Broken many = broken(inNoto(p(std::u16string(20'000, u'\u00AD') + u"wwwwwww")), *shaper, 100);
    CHECK(many.layout.lines.back()->end == 20'007);
}
