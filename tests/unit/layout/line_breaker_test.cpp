#include "layout/line_breaker.h"

#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/layout.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

// With FakeShaper and the built-in 10 point font, each letter is 5 points wide and a line 10 points high,
// with the baseline at 8.
namespace {

using Starts = std::vector<std::uint32_t>;
using Kind = LinePart::Kind;

Broken lines(const Document& document, double width, std::uint32_t from = 0) {
    FakeShaper shaper;
    return broken(document, shaper, pt(width), from);
}
Broken lines(Paragraph paragraph, double width) { return lines(doc(std::move(paragraph)), width); }

// Each part of a line as {x, width} in points.
struct Box {
    double x = 0, width = 0;
    bool operator==(const Box&) const = default;
};
std::vector<Box> boxes(const Line& line) {
    std::vector<Box> result;
    result.reserve(line.parts.size());
    for (const LinePart& part : line.parts)
        result.push_back({toPoints(part.x), toPoints(part.width)});
    return result;
}
std::vector<Box> boxes(const Broken& shown, std::size_t line = 0) {
    return boxes(*shown.layout.lines.at(line));
}
using Boxes = std::vector<Box>;

// The left end of each cluster of a part, in points from its own left end.
std::vector<double> placesOf(const LinePart& part) {
    std::vector<double> result;
    result.reserve(part.glyphs.clusters.size());
    for (const PlacedCluster& cluster : part.glyphs.clusters)
        result.push_back(toPoints(cluster.x));
    return result;
}

ParagraphProps tabs(std::vector<TabStop> stops) { return only(&ParagraphProps::tabs, std::move(stops)); }
ParagraphProps aligned(Alignment alignment) { return only(&ParagraphProps::alignment, alignment); }

Image image(double width, double height) {
    Image result;
    result.width = pt(width);
    result.height = pt(height);
    return result;
}

} // namespace

TEST_CASE("a line ends behind the last word that fits, and its spaces may reach over the end") {
    CHECK(startsOf(lines(p(u"aaa bbb ccc"), 35).layout) == Starts{0, 8, 11});
    CHECK(startsOf(lines(p(u"aaa bbb ccc"), 34.9).layout) == Starts{0, 4, 8, 11});
    CHECK(startsOf(lines(p(u"aaa     bbb"), 15).layout) == Starts{0, 8, 11});
    const Broken shown = lines(p(u"aaa bbb ccc"), 35);
    CHECK(boxes(shown) == Boxes{{0, 40}});
    CHECK(shown.layout.lines[0]->height == pt(10));
    CHECK(shown.layout.lines[0]->baseline == pt(8));
    CHECK(shown.layout.lines[1]->parts.at(0).begin == 8);
    CHECK(shown.layout.lines[1]->parts.at(0).end == 11);
    // Clusters are offsets of the paragraph, positions count from the part.
    CHECK(shown.layout.lines[1]->parts.at(0).glyphs.visual.at(0).clusters == Starts{8, 9, 10});
    CHECK(shown.layout.lines[1]->parts.at(0).glyphs.visual.at(0).positions.at(1) == Point{pt(5), 0});
}

TEST_CASE("which other widths give the same lines") {
    const ParagraphLayout wrapped = lines(p(u"aaa bbb ccc"), 37).layout; // aaa bbb|ccc
    CHECK(wrapped.leastWidth == pt(35));
    CHECK(wrapped.mostWidth == pt(55) - 1);
    CHECK(lines(p(u"aaa"), 50).layout.leastWidth == pt(15));
    CHECK(lines(p(u"aaa"), 50).layout.mostWidth == maxLength);
    for (const ParagraphProps& props :
         {aligned(Alignment::End), aligned(Alignment::Justify), only(&ParagraphProps::indentStart, pt(1)),
          only(&ParagraphProps::indentEnd, pt(1)), only(&ParagraphProps::indentFirstLine, pt(1)),
          only(&ParagraphProps::rightToLeft, true)}) {
        const ParagraphLayout none = lines(with(props, p(u"aaa bbb")), 37).layout;
        CHECK(none.mostWidth < none.leastWidth);
    }
    const ParagraphLayout tabbed = lines(p(u"a\tb"), 90).layout;
    CHECK(tabbed.mostWidth < tabbed.leastWidth);
    // A word ends before the space in front of a break, although no line may end between them.
    const ParagraphLayout wide = lines(p(u"aaa b\u3000\ncc"), 22).layout; // aaa|b|cc
    CHECK(startsOf(wide) == Starts{0, 4, 7, 9});
    CHECK(wide.mostWidth == pt(25) - 1);

    std::size_t others = 0;
    for (std::uint32_t seed = 1; seed <= 2000; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        std::u16string text;
        for (std::size_t size = static_cast<std::size_t>(random() % 40); size > 0; --size)
            text += u"abcd  \n\u00AD\u05D0\u3000"[static_cast<std::size_t>(random() % 10)];
        const double width = static_cast<double>(random() % 120);
        const ParagraphLayout layout = lines(p(text), width).layout;
        for (const Emu other : {layout.leastWidth, layout.mostWidth,
                                layout.leastWidth + static_cast<Emu>(random() % 100'000)}) {
            if (other < layout.leastWidth || other > layout.mostWidth)
                continue;
            ++others;
            FakeShaper shaper;
            const ParagraphLayout again = broken(doc(p(text)), shaper, other).layout;
            REQUIRE(std::ranges::equal(layout.lines, again.lines, isEqual<Line>));
        }
    }
    CHECK(others > 4000);
}

TEST_CASE("bad text and narrow columns: each line takes at least one cluster") {
    CHECK(startsOf(lines(p(u"aa bbbbbbbb cc"), 20).layout) == Starts{0, 3, 7, 12, 14});
    CHECK(startsOf(lines(p(u"abc"), 4).layout) == Starts{0, 1, 2, 3});
    CHECK(startsOf(lines(p(u"a\u0301b"), 0).layout) == Starts{0, 2, 3});
    CHECK(startsOf(lines(p(u"a\u0301b"), -100).layout) == Starts{0, 2, 3});
    CHECK(startsOf(lines(p(u"a b"), 0).layout) == Starts{0, 2, 3});
    CHECK(startsOf(lines(p(std::u16string(1000, u' ')), 20).layout) == Starts{0, 1000});
    CHECK(startsOf(lines(p(std::u16string(100'000, u'x')), 50).layout).size() == 10'001);
    CHECK(startsOf(lines(p(std::u16string(100'000, u'x')), 0).layout).size() == 100'001);
    CHECK(startsOf(lines(p(std::u16string(100'000, u'\t')), 0).layout).size() == 100'001);
}

TEST_CASE("an empty paragraph has one line, as high as the font of its mark") {
    Paragraph empty = p();
    empty.mark.props = ref(only(&RunProps::size, pt(20)));
    const Broken shown = lines(empty, 100);
    REQUIRE(startsOf(shown.layout) == Starts{0, 0});
    CHECK(shown.layout.lines[0]->height == pt(20));
    CHECK(shown.layout.lines[0]->baseline == pt(16));
    CHECK(shown.layout.lines[0]->parts.empty());

    Paragraph large = p(u"aaa bbb"); // and so does the last line of text
    large.mark.props = empty.mark.props;
    CHECK(lines(large, 20).layout.lines.at(0)->height == pt(10));
    CHECK(lines(large, 20).layout.lines.at(1)->height == pt(20));
    Paragraph open = p(u"aaa\n"); // that is the empty one here
    open.mark.props = empty.mark.props;
    CHECK(lines(open, 20).layout.lines.at(0)->height == pt(10));
    CHECK(lines(open, 20).layout.lines.at(1)->height == pt(20));
}

TEST_CASE("line breaks and page breaks end a line") {
    CHECK(startsOf(lines(p(u"ab\ncd\n\ne"), 100).layout) == Starts{0, 3, 6, 7, 8});
    CHECK(startsOf(lines(p(u"ab\n"), 100).layout) == Starts{0, 3, 3});
    CHECK(startsOf(lines(p(u"ab\n"), 0).layout) == Starts{0, 1, 3, 3}); // the break needs no room
    const Broken shown = lines(p({r(u"ab"), obj(Break{}), r(u"cd"), obj(Break{BreakKind::Column})}), 100);
    CHECK(startsOf(shown.layout) == Starts{0, 3, 6});
    CHECK(shown.layout.lines[0]->endsPage);
    CHECK(shown.layout.lines[1]->endsPage);
    CHECK(boxes(shown) == Boxes{{0, 10}});
    CHECK_FALSE(lines(p(u"ab\n"), 100).layout.lines[0]->endsPage);
    CHECK(lines(p({obj(Break{})}), 100).layout.lines[0]->height == pt(10));
}

TEST_CASE("alignment and indents") {
    CHECK(boxes(lines(with(aligned(Alignment::End), p(u"aaa bbb")), 20)) ==
          Boxes{{5, 20}}); // the space hangs
    CHECK(boxes(lines(with(aligned(Alignment::Center), p(u"aaa bbb")), 25)) == Boxes{{5, 20}});
    CHECK(boxes(lines(with(aligned(Alignment::Center), p(u"aaaaaa")), 1)) == Boxes{{0, 5}}); // never outside

    ParagraphProps props;
    props.indentStart = pt(20);
    props.indentEnd = pt(10);
    props.indentFirstLine = pt(5);
    const Broken shown = lines(with(props, p(u"aaaa bbbbb ccccc")), 55); // 20 and 25 points are left
    CHECK(startsOf(shown.layout) == Starts{0, 5, 11, 16});
    CHECK(boxes(shown) == Boxes{{25, 25}});
    CHECK(boxes(shown, 1) == Boxes{{20, 30}});
    props.indentFirstLine = pt(-30);
    CHECK(boxes(lines(with(props, p(u"aaaa bbbb")), 55)) == Boxes{{-10, 45}});

    props.alignment = Alignment::Start;
    props.rightToLeft = true; // start is right
    props.indentFirstLine = pt(0);
    const Broken right = lines(with(props, p(u"\u05D0\u05D1\u05D2 \u05D3\u05D4\u05D5\u05D6\u05D7")), 55);
    CHECK(boxes(right) == Boxes{{15, 20}}); // the space hangs on the left
    CHECK(boxes(right, 1) == Boxes{{10, 25}});
}

TEST_CASE("line heights") {
    const auto height = [](LineSpacingRule rule, std::int64_t value) {
        const Broken shown =
            lines(with(only(&ParagraphProps::lineSpacing, LineSpacing{rule, value}), p(u"a")), 100);
        return Box{toPoints(shown.layout.lines[0]->baseline), toPoints(shown.layout.lines[0]->height)};
    };
    using enum LineSpacingRule;
    CHECK(height(Multiple, 240) == Box{8, 10});
    CHECK(height(Multiple, 360) == Box{8, 15}); // more is below
    CHECK(height(Multiple, 120) == Box{3, 5});  // less is missing above
    CHECK(height(AtLeast, pt(9)) == Box{8, 10});
    CHECK(height(AtLeast, pt(14)) == Box{12, 14});
    CHECK(height(Exactly, pt(14)) == Box{12, 14});
    CHECK(height(Exactly, pt(6)) == Box{4, 6});
    for (const LineSpacingRule rule : {Multiple, Exactly}) // makes no sense
        CHECK(height(rule, 0) == Box{8, 10});
    CHECK(height(AtLeast, -5) == Box{8, 10});
    CHECK(height(Exactly, std::numeric_limits<std::int64_t>::max()).width == toPoints(maxLength));
    CHECK(height(Multiple, std::numeric_limits<std::int64_t>::max()).width > 10);
    CHECK(height(Multiple, std::numeric_limits<std::int64_t>::min()) == Box{8, 10});
}

TEST_CASE("the tallest of a line gives its height, and raised text counts where it is") {
    const Broken mixed = lines(p({r(u"a"), r(u"b", only(&RunProps::size, pt(20)))}), 100);
    CHECK(mixed.layout.lines[0]->height == pt(20));

    const Broken raised = lines(p({r(u"a"), r(u"b", only(&RunProps::raise, pt(6)))}), 100);
    CHECK(raised.layout.lines[0]->baseline == pt(14));
    CHECK(raised.layout.lines[0]->height == pt(16));
    const Broken lowered = lines(p({r(u"a"), r(u"b", only(&RunProps::raise, pt(-6)))}), 100);
    CHECK(lowered.layout.lines[0]->baseline == pt(8));
    CHECK(lowered.layout.lines[0]->height == pt(16));
    std::vector<Emu> ys;
    for (const GlyphSpan& span : raised.layout.lines[0]->parts.at(0).glyphs.visual)
        for (const Point& point : span.positions)
            ys.push_back(point.y);
    CHECK(ys == std::vector<Emu>{0, pt(-6)});

    // Superscript goes up by a third of the size of the run, subscript down by a sixth.
    const Broken super =
        lines(p({r(u"b", only(&RunProps::verticalPosition, VerticalPosition::Superscript))}), 100);
    const Emu small = pt(10) / 3 * 2;
    CHECK(super.layout.lines[0]->parts.at(0).glyphs.visual.at(0).positions.at(0).y == -small / 2);
    const Broken sub =
        lines(p({r(u"b", only(&RunProps::verticalPosition, VerticalPosition::Subscript))}), 100);
    CHECK(sub.layout.lines[0]->parts.at(0).glyphs.visual.at(0).positions.at(0).y == small / 4);
}

TEST_CASE("tab stops of each kind") {
    using enum TabKind;
    const auto x = [](std::vector<TabStop> stops, std::u16string text, double width = 200) {
        return boxes(lines(with(tabs(std::move(stops)), p(std::move(text))), width));
    };
    CHECK(x({{pt(50)}}, u"ab\tcd") == Boxes{{0, 10}, {10, 40}, {50, 10}});
    CHECK(x({{pt(50), Center}}, u"ab\tcdef") == Boxes{{0, 10}, {10, 30}, {40, 20}});
    CHECK(x({{pt(50), End}}, u"ab\tcdef") == Boxes{{0, 10}, {10, 20}, {30, 20}});
    CHECK(x({{pt(50), Decimal}}, u"ab\t12.345") == Boxes{{0, 10}, {10, 30}, {40, 30}});
    CHECK(x({{pt(50), Decimal}}, u"ab\t12") == Boxes{{0, 10}, {10, 30}, {40, 10}});
    CHECK(x({{pt(50), Bar}, {pt(60)}}, u"ab\tc") == Boxes{{0, 10}, {10, 50}, {60, 5}});
    CHECK(x({{pt(12), End}}, u"ab\tcdef") == Boxes{{0, 10}, {10, 0}, {10, 20}}); // no room: right behind
    CHECK(x({{pt(5)}, {pt(10)}, {pt(20)}}, u"ab\tc") == Boxes{{0, 10}, {10, 10}, {20, 5}}); // the next one
    CHECK(x({}, u"ab\tc\td") == Boxes{{0, 10}, {10, 26}, {36, 5}, {41, 31}, {72, 5}});
    CHECK(x({{pt(50), End}, {pt(100)}}, u"\ta\tb") == Boxes{{0, 45}, {45, 5}, {50, 50}, {100, 5}});

    // At the end of the line, as in a contents list, and a stop behind that.
    CHECK(x({{pt(100), End, TabLeader::Dot}}, u"ab\t17", 100) == Boxes{{0, 10}, {10, 80}, {90, 10}});
    CHECK(x({{pt(120), End, TabLeader::Dot}}, u"ab\t17", 100) == Boxes{{0, 10}, {10, 80}, {90, 10}});
    const Broken dots = lines(with(tabs({{pt(100), End, TabLeader::Dot}}), p(u"ab\t17")), 100);
    CHECK(dots.layout.lines[0]->parts.at(1).leader == TabLeader::Dot);
    CHECK(dots.layout.lines[0]->parts.at(1).kind == Kind::Tab);

    // One that does not fit goes to the next line.
    const Broken wrapped = lines(with(tabs({{pt(50)}}), p(u"aaaaaaaaaaa\tb")), 60);
    CHECK(startsOf(wrapped.layout) == Starts{0, 11, 13});
    CHECK(boxes(wrapped, 1) == Boxes{{0, 50}, {50, 5}});
    // Text that does not fit behind a tab takes the next line without it.
    CHECK(startsOf(lines(with(tabs({{pt(50)}}), p(u"a\tbbb")), 60).layout) == Starts{0, 2, 5});

    ParagraphProps right = tabs({{pt(50)}});
    right.rightToLeft = true;
    CHECK(boxes(lines(with(right, p(u"\u05D0\u05D1\t\u05D2")), 100)) == Boxes{{45, 5}, {50, 40}, {90, 10}});
}

TEST_CASE("a hanging indent is a tab stop, and default stops may make no sense") {
    ParagraphProps props;
    props.indentStart = pt(20);
    props.indentFirstLine = pt(-20);
    CHECK(boxes(lines(with(props, p(u"ab\tc")), 100)) == Boxes{{0, 10}, {10, 10}, {20, 5}});
    for (const Emu stop : {Emu{0}, Emu{-5}, std::numeric_limits<Emu>::min()}) {
        Document document = doc(p(u"\ta"));
        DocSettings settings;
        settings.defaultTabStop = stop;
        document.settings = ref(settings);
        CHECK(boxes(lines(document, 100)) == Boxes{{0, 36}, {36, 5}});
    }
}

TEST_CASE("a tab always moves to a stop behind it, also left of the region") {
    const auto tabAt = [](double indent) {
        return boxes(lines(with(only(&ParagraphProps::indentStart, pt(indent)), p(u"\tb")), 200));
    };
    CHECK(tabAt(-37) == Boxes{{-37, 1}, {-36, 5}});
    CHECK(tabAt(-36) == Boxes{{-36, 36}, {0, 5}});
    CHECK(tabAt(-35) == Boxes{{-35, 35}, {0, 5}});
    CHECK(tabAt(-72) == Boxes{{-72, 36}, {-36, 5}});
    CHECK(tabAt(0) == Boxes{{0, 36}, {36, 5}});
}

TEST_CASE("the first of several stops counts, and the first period") {
    ParagraphProps props = tabs({{pt(20)}});
    props.indentStart = pt(40);
    props.indentFirstLine = pt(-40);
    CHECK(boxes(lines(with(props, p(u"a\tb\tc")), 200)) ==
          Boxes{{0, 5}, {5, 15}, {20, 5}, {25, 15}, {40, 5}});
    const Broken number = lines(with(tabs({{pt(50), TabKind::Decimal}}), p(u"\t12.3.45")), 200);
    CHECK(boxes(number) == Boxes{{0, 40}, {40, 35}});
}

TEST_CASE("indents leave room for text in the region") {
    const auto first = [](double start, double end, double width) {
        ParagraphProps props;
        props.indentStart = pt(start);
        props.indentEnd = pt(end);
        return lines(with(props, p(u"aaa bbb ccc ddd")), width);
    };
    // Half an inch, which here is 7 letters.
    CHECK(boxes(first(700, 0, 468)).at(0) == Box{432, 40});
    CHECK(startsOf(first(700, 0, 468).layout) == Starts{0, 8, 15});
    CHECK(startsOf(first(0, 700, 468).layout) == Starts{0, 8, 15});
    CHECK(boxes(first(0, 700, 468)).at(0) == Box{0, 40});
    CHECK(boxes(first(100, 150, 200)).at(0) == Box{14, 40}); // the start gives way
    CHECK(boxes(first(100, 50, 200)).at(0).x == 100);
    CHECK(boxes(first(40, 0, 40)).at(0) == Box{30, 10});  // a quarter of a narrow region
    CHECK(boxes(first(20, 10, 55)).at(0) == Box{20, 20}); // that is room enough
    ParagraphProps props = only(&ParagraphProps::indentFirstLine, pt(700));
    CHECK(boxes(lines(with(props, p(u"aaa bbb ccc")), 100)).at(0) == Box{75, 20});
}

TEST_CASE("list labels stand before the first line") {
    const auto listed = [](Alignment alignment, LabelSuffix suffix, double indent, double hanging) {
        ParagraphProps props = only(&ParagraphProps::numbering, NumId{1});
        props.indentStart = pt(indent);
        props.indentFirstLine = pt(-hanging);
        Document document = doc(with(props, p(u"aaa bbb")));
        NumberingLevel level;
        level.text = u"%1.";
        level.suffix = suffix;
        level.alignment = alignment;
        level.run = ref(only(&RunProps::size, pt(20))); // 10 points a letter
        Numbering numbering;
        numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
        numbering.instances.push_back({{1}, {0}, {}});
        document.numbering = ref(numbering);
        return lines(document, 60);
    };
    using enum LabelSuffix;
    const Broken shown = listed(Alignment::Start, Tab, 40, 30);
    CHECK(startsOf(shown.layout) == Starts{0, 4, 7});
    CHECK(boxes(shown) == Boxes{{10, 20}, {40, 20}});
    CHECK(boxes(shown, 1) == Boxes{{40, 15}});
    CHECK(shown.layout.lines[0]->parts[0].kind == Kind::Label);
    CHECK(shown.layout.lines[0]->height == pt(20));
    CHECK(shown.layout.lines[1]->height == pt(10));
    CHECK(boxes(listed(Alignment::End, Tab, 40, 10)) == Boxes{{10, 20}, {40, 20}});
    CHECK(boxes(listed(Alignment::Center, Tab, 40, 20)) == Boxes{{10, 20}, {40, 20}});
    CHECK(boxes(listed(Alignment::Start, Nothing, 10, 10)) == Boxes{{0, 20}, {20, 35}});
    CHECK(boxes(listed(Alignment::Start, Space, 10, 10)) == Boxes{{0, 30}, {30, 20}});
    CHECK(boxes(listed(Alignment::Start, Tab, 0, 0)) == Boxes{{0, 20}, {36, 20}}); // the next default stop

    // The leader of the stop behind a label is a part of its own without text.
    ParagraphProps props = only(&ParagraphProps::numbering, NumId{1});
    for (const bool isRight : {false, true}) {
        props.rightToLeft = isRight;
        props.tabs = {{pt(40), TabKind::Start, TabLeader::Dot}};
        Document document = doc(with(props, p(u"aa")));
        NumberingLevel level;
        level.text = u"%1.";
        Numbering numbering;
        numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
        numbering.instances.push_back({{1}, {0}, {}});
        document.numbering = ref(numbering);
        const Broken led = lines(document, 60);
        CHECK(boxes(led) ==
              (isRight ? Boxes{{10, 10}, {20, 30}, {50, 10}} : Boxes{{0, 10}, {10, 30}, {40, 10}}));
        const LinePart& leader = led.layout.lines[0]->parts[1];
        CHECK(leader.kind == Kind::Label);
        CHECK(leader.leader == TabLeader::Dot);
        CHECK((leader.begin == 0 && leader.end == 0));
    }
}

TEST_CASE("a letter that becomes several capitals stays on one line") {
    const RunProps caps = only(&RunProps::caps, true);
    // a, SS, SS, b in words wider than the line.
    CHECK(startsOf(lines(p({r(u"a\u00DF\u00DFb", caps)}), 10).layout) == Starts{0, 1, 3, 5, 6});
    CHECK(startsOf(lines(p({r(u"aa\u00DFb", caps)}), 15).layout) == Starts{0, 2, 5});
    // Even if it is alone on a line that is too narrow for it, and with small capitals.
    CHECK(startsOf(lines(p({r(u"\u00DF\u00DF", caps)}), 5).layout) == Starts{0, 2, 4});
    CHECK(startsOf(lines(p({r(u"\uFB03x", only(&RunProps::smallCaps, true))}), 5).layout) == Starts{0, 3, 4});
    // What a field shows may break anywhere, though it is one unit too.
    Field number;
    number.cached = slice({r(u"1234", caps)});
    CHECK(startsOf(lines(p({obj(number)}), 10).layout) == Starts{0, 2, 4});
}

TEST_CASE("small capitals stand on one line, also when they are raised, and in a list label") {
    RunProps props = only(&RunProps::smallCaps, true);
    props.size = pt(15);
    props.verticalPosition = VerticalPosition::Superscript;
    const Broken shown = lines(p({r(u"Ab", props)}), 100);
    const LinePart& text = shown.layout.lines[0]->parts.at(0);
    REQUIRE(text.glyphs.visual.size() == 2);
    CHECK(text.glyphs.visual[0].font.size == pt(10));
    CHECK(text.glyphs.visual[1].font.size == pt(8));
    CHECK(text.glyphs.visual[0].positions[0].y == -pt(5));
    CHECK(text.glyphs.visual[1].positions[0].y == -pt(5));

    Document document = doc(with(only(&ParagraphProps::numbering, NumId{1}), p(u"x")));
    NumberingLevel level;
    level.text = u"Ab\u00DF";
    level.suffix = LabelSuffix::Nothing;
    level.run = ref(only(&RunProps::smallCaps, true));
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    document.numbering = ref(numbering);
    const Broken listed = lines(document, 100);
    const LinePart& label = listed.layout.lines[0]->parts.at(0);
    CHECK(label.width == pt(5 + 3 * 4));
    REQUIRE(label.glyphs.visual.size() == 2);
    CHECK(label.glyphs.visual[1].glyphs == std::vector<std::uint32_t>{u'B', u'S', u'S'});
}

TEST_CASE("justified text widens its spaces but for the last line") {
    const ParagraphProps props = aligned(Alignment::Justify);
    const Broken shown = lines(with(props, p(u"a b c ddddd e f")), 32);
    REQUIRE(startsOf(shown.layout) == Starts{0, 6, 12, 15});
    // 25 points of text, and 7 for two spaces; the space at the end keeps its width.
    const LineGlyphs& glyphs = shown.layout.lines[0]->parts.at(0).glyphs;
    CHECK(glyphs.width == pt(37));
    CHECK(glyphs.visual.at(0).advance == pt(37));
    std::vector<double> xs;
    for (const Point& point : glyphs.visual.at(0).positions)
        xs.push_back(toPoints(point.x));
    CHECK(xs == std::vector<double>{0, 5, 13.5, 18.5, 27, 32});
    CHECK(placesOf(shown.layout.lines[0]->parts.at(0)) == xs);
    CHECK(boxes(shown, 1) == Boxes{{0, 30}}); // nothing to widen
    CHECK(boxes(shown, 2) == Boxes{{0, 15}});

    CHECK(boxes(lines(with(aligned(Alignment::Distribute), p(u"a b")), 32)) == Boxes{{0, 32}});
    CHECK(boxes(lines(with(props, p(u"a b\nc")), 32)) == Boxes{{0, 32}});
    CHECK(boxes(lines(with(props, p(u"a b\n")), 32)) == Boxes{{0, 32}});
    CHECK(boxes(lines(with(props, p({r(u"a b"), obj(Break{}), r(u"c")})), 32)) == Boxes{{0, 15}});
    // Only behind the last tab, and to the last unit.
    const Broken tabbed = lines(with(props, p(u"a b\tc d e fffff")), 70);
    REQUIRE(startsOf(tabbed.layout) == Starts{0, 10, 15});
    CHECK(boxes(tabbed) == Boxes{{0, 15}, {15, 21}, {36, 39}});
    const Broken odd = lines(with(props, p(u"a b c d ddddd")), 41.111);
    CHECK(odd.layout.lines[0]->parts[0].width - pt(5) == pt(41.111));

    ParagraphProps right = props;
    right.rightToLeft = true;
    const Broken hebrew = lines(with(right, p(u"\u05D0 \u05D1 \u05D2 \u05D3\u05D3\u05D3\u05D3\u05D3")), 32);
    CHECK(boxes(hebrew) == Boxes{{-5, 37}});
}

TEST_CASE("a space with an accent is not widened, and takes nothing from the others") {
    const Broken shown = lines(with(aligned(Alignment::Justify), p(u"a b \u0301c ddddd")),
                               32); // 4 clusters, a space, 25 points
    REQUIRE(startsOf(shown.layout).at(1) == 7);
    const LinePart& part = shown.layout.lines[0]->parts.at(0);
    CHECK(placesOf(part) == std::vector<double>{0, 5, 17, 22, 27, 32});
    CHECK(part.width == pt(37));
}

TEST_CASE("clusters are offsets of the paragraph, and every character but a break has a part") {
    const Broken shown = lines(p({r(u"ab\tcd"), obj(NoteRef{{2}, true}), r(u"e\n")}), 200);
    const Line& line = *shown.layout.lines.at(0);
    REQUIRE(line.parts.size() == 5);
    CHECK(line.parts[2].glyphs.clusters == std::vector<PlacedCluster>{{3, 0, false}, {4, pt(5), false}});
    CHECK(line.parts[3].kind == Kind::Object); // the mark of the note is in the text, so this shows nothing
    CHECK(line.parts[3].width == 0);
    CHECK(line.parts[3].glyphs.clusters.empty());
    CHECK(line.parts[4].begin == 6);
}

TEST_CASE("a line tells where its text starts, also if it has none") {
    const auto start = [](const ParagraphProps& props, std::size_t line = 0,
                          const std::u16string& text = {}) {
        return toPoints(lines(with(props, p(text)), 100).layout.lines.at(line)->start);
    };
    ParagraphProps props;
    props.indentStart = pt(20);
    props.indentFirstLine = pt(10);
    CHECK(start(props) == 30);
    CHECK(start(props, 1, u"a\n") == 20);
    CHECK(start(props, 0, u"a") == 30);
    props.alignment = Alignment::End;
    CHECK(start(props) == 100);
    CHECK(start(props, 0, u"aa") == 90);
    props.alignment = Alignment::Center;
    CHECK(start(props) == 65);
    props.rightToLeft = true; // the right end
    CHECK(start(props) == 35);
    props.alignment = Alignment::Start;
    CHECK(start(props) == 70);
}

TEST_CASE("images, opaque objects and notes in a line") {
    const Broken shown = lines(p({r(u"ab"), obj(image(30, 40)), r(u"cd")}), 100);
    CHECK(boxes(shown) == Boxes{{0, 10}, {10, 30}, {40, 10}});
    CHECK(shown.layout.lines[0]->baseline == pt(40));
    CHECK(shown.layout.lines[0]->height == pt(42));
    CHECK(shown.layout.lines[0]->parts[1].kind == Kind::Object);
    CHECK(shown.layout.lines[0]->parts[1].height == pt(40));
    CHECK(startsOf(lines(p({r(u"ab"), obj(image(30, 40)), r(u"cd")}), 40).layout) == Starts{0, 3, 5});
    CHECK(startsOf(lines(p({r(u"ab"), obj(image(30, 40)), r(u"cd")}), 35).layout) == Starts{0, 2, 3, 5});
    CHECK(startsOf(lines(p({obj(image(300, 40)), obj(image(300, 40))}), 35).layout) == Starts{0, 1, 2});
    const Broken negative = lines(p({obj(image(-30, -40)), r(u"a")}), 100);
    CHECK(boxes(negative) == Boxes{{0, 0}, {0, 5}});
    Image huge;
    huge.width = huge.height = std::numeric_limits<Emu>::max();
    CHECK(lines(p({obj(huge)}), 100).layout.lines[0]->baseline == maxLength);

    // A note shows its number and stays with the word; one with a mark of its own shows nothing.
    const NoteRef note{{2}, false}, own{{2}, true};
    const Broken noted = lines(p({obj(note), r(u"aaa bbb"), obj(own), obj(note), r(u" c")}), 30);
    CHECK(startsOf(noted.layout) == Starts{0, 5, 12});
    const Line& second = *noted.layout.lines[1];
    CHECK(boxes(second) == Boxes{{0, 15}, {15, 0}, {15, 5}, {20, 10}});
    CHECK(second.parts[1].glyphs.visual.empty());
    CHECK(second.parts[2].glyphs.visual.at(0).glyphs == Starts{u'2'});
    CHECK(second.parts[2].glyphs.visual.at(0).clusters == Starts{9});

    OpaqueInline chart;
    chart.xml = ref(OpaqueXml{"<x/>", {}, {}, u"Chart", {}});
    CHECK(boxes(lines(p({obj(chart), obj(OpaqueInline{})}), 100)) == Boxes{{0, 25}, {25, 10}});
}

TEST_CASE("resuming at the start of each line gives the same lines") {
    ParagraphProps props = tabs({{pt(30), TabKind::End}, {pt(50), TabKind::Center}});
    props.alignment = Alignment::Justify;
    props.indentStart = pt(10);
    props.indentFirstLine = pt(-10);
    const Paragraph paragraph =
        with(props, p({r(u"aaa bb cccc\tdd e\u0301e\t"), obj(NoteRef{{2}, false}), r(u"bbb \n", bold()),
                       obj(image(20, 20)), r(u"\u05D0\u05D1 \u05D2\u05D3 \t\t ffffffffffffffffffffffff "),
                       obj(NoteRef{{2}, false}), obj(Break{}), r(u"gg hh ii jj kk ll\n")}));
    for (const double width : {0.0, 30.0, 47.0, 60.0, 90.0}) {
        const Document document = doc(paragraph);
        const Broken whole = lines(document, width);
        for (std::size_t i = 0; i < whole.layout.lines.size(); ++i) {
            const std::uint32_t from = whole.layout.lines[i]->begin;
            if (i > 0 && whole.layout.lines[i - 1]->begin == from)
                continue;
            const Broken rest = lines(document, width, from);
            INFO("width " << width << " from " << from);
            REQUIRE(std::ranges::equal(
                rest.layout.lines,
                std::ranges::subrange(whole.layout.lines.begin() + static_cast<std::ptrdiff_t>(i),
                                      whole.layout.lines.end()),
                [](const auto& a, const auto& b) { return *a == *b; }));
        }
    }
}

TEST_CASE("the space between paragraphs") {
    const auto resolved = [](ParagraphProps props) {
        StyleResolver resolver;
        return *resolver.paragraph(Document(), ref(std::move(props)));
    };
    ParagraphProps props;
    props.spaceBefore = pt(3);
    props.spaceAfter = pt(4);
    const ParagraphProps plain = resolved(props);
    CHECK(spaceBetween(&plain, plain) == pt(7));
    CHECK(spaceBetween(nullptr, plain) == pt(3));
    ParagraphProps contextual = plain;
    contextual.contextualSpacing = true;
    CHECK(spaceBetween(&contextual, plain) == pt(3)); // each leaves out its own
    CHECK(spaceBetween(&plain, contextual) == pt(4));
    CHECK(spaceBetween(&contextual, contextual) == 0);
    CHECK(spaceBetween(nullptr, contextual) == pt(3));
    ParagraphProps other = contextual;
    other.style = "Other";
    CHECK(spaceBetween(&contextual, other) == pt(7));

    ParagraphProps automatic = plain;
    automatic.spaceBeforeAuto = automatic.spaceAfterAuto = true;
    CHECK(spaceBetween(&automatic, plain) == pt(17));
    CHECK(spaceBetween(&automatic, automatic) == pt(14));
    ParagraphProps bad = plain;
    bad.spaceBefore = std::numeric_limits<Emu>::min();
    bad.spaceAfter = std::numeric_limits<Emu>::max();
    CHECK(spaceBetween(&bad, bad) == maxLength);
}

TEST_CASE("the text behind a label stays in the region") {
    const auto listed = [](const std::u16string& label, Emu stop) {
        Document document = doc(with(only(&ParagraphProps::numbering, NumId{1}), p(u"aa bb")));
        NumberingLevel level;
        level.text = label;
        level.paragraph = ref(tabs({{stop}}));
        Numbering numbering;
        numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
        numbering.instances.push_back({{1}, {0}, {}});
        document.numbering = ref(numbering);
        return lines(document, 100);
    };
    CHECK(boxes(listed(u"-", pt(300))) == Boxes{{0, 5}, {75, 25}}); // as if that were its indent
    CHECK(boxes(listed(u"-", pt(80))) == Boxes{{0, 5}, {80, 15}});
    CHECK(boxes(listed(std::u16string(30, u'-'), pt(300))) == Boxes{{0, 150}, {150, 5}});
    for (const Emu stop : {std::numeric_limits<Emu>::min(), Emu{-1}, Emu{0}, std::numeric_limits<Emu>::max()})
        CHECK(listed(u"-", stop).layout.lines.back()->end == 5);
}

TEST_CASE("sizes from a damaged file") {
    constexpr Emu least = std::numeric_limits<Emu>::min(), most = std::numeric_limits<Emu>::max();
    for (const Emu value : {least, Emu{-1}, Emu{0}, most}) {
        ParagraphProps props = tabs({{value, TabKind::End}, {value, TabKind::Center}});
        props.indentStart = props.indentEnd = props.indentFirstLine = value;
        const Broken shown = lines(doc(with(props, p(u"ab\tcd ef"))), 100);
        CHECK(shown.layout.lines.back()->end == 8);
        FakeShaper shaper;
        for (const Emu width : {least, most})
            CHECK(broken(doc(p(u"ab\tcd ef")), shaper, width).layout.lines.back()->end == 8);
    }
}
