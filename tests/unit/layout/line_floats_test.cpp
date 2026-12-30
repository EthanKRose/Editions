#include "layout/line_breaker.h"

#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/floats.h"
#include "support/layout.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Lines beside floats, as data. With FakeShaper each letter is 5 points wide and a line 10 points high.

using namespace de;
using namespace de::test;

namespace {

Exclusion keep(double x, double y, double width, double height, WrapSide side = WrapSide::Both) {
    return {{pt(x), pt(y), pt(width), pt(height)}, side, false};
}

ParagraphLayout around(Paragraph paragraph, double width, std::vector<Exclusion> exclusions, double top = 0,
                       double limit = 1000) {
    const Document document = doc(std::move(paragraph));
    const Paragraph& first = get<Paragraph>(body(document), 0);
    FakeShaper shaper;
    StyleResolver resolver;
    const DerivedData derived = computeDerivedData(document);
    const InlineContent content = inlineContent(document, first, derived, RevisionView::AllMarkup, resolver);
    const Ref<ParagraphProps> props = resolver.paragraph(document, first.props);
    const Ref<RunProps> mark = resolver.run(document, first.props, first.mark.props);
    const Ref<RunProps> look = resolver.label(document, first.props, first.mark.props);
    return breakLinesAround(
        {content, *props, *mark, derived.label(first.id), look.get(), document.settings->defaultTabStop},
        shaper, pt(width), 0, {std::move(exclusions), pt(top), pt(limit)});
}

// Each line as the place of its top and that of its parts: "0: 0-50 200-250".
std::vector<std::string> placesOf(const ParagraphLayout& layout, double top = 0) {
    std::vector<std::string> result;
    Emu y = pt(top);
    const auto shown = [](Emu length) { return std::to_string(static_cast<int>(toPoints(length))); };
    for (const Ref<Line>& line : layout.lines) {
        y += line->above;
        std::string text = shown(y) + ":";
        for (const LinePart& part : line->parts)
            text += " " + shown(part.x) + "-" + shown(part.x + part.width);
        result.push_back(text);
        y += line->height;
    }
    return result;
}
using Texts = std::vector<std::string>;

std::u16string words(int count) {
    std::u16string result;
    for (int i = 0; i < count; ++i)
        result += u"abcd ";
    return result;
}
ParagraphProps aligned(Alignment alignment) { return only(&ParagraphProps::alignment, alignment); }

} // namespace

TEST_CASE("a line beside a float is cut into the parts left and right of it") {
    // 300 wide, 100 are taken in the middle for two lines and a half.
    const std::vector<Exclusion> middle{keep(100, 0, 100, 25)};
    CHECK(placesOf(around(p(words(39)), 300, middle)) ==
          Texts{"0: 0-100 200-300", "10: 0-100 200-300", "20: 0-100 200-300", "30: 0-300", "40: 0-75"});
    // The text goes on from one part to the next, in one line.
    const ParagraphLayout layout = around(p(words(39)), 300, middle);
    CHECK(layout.lines.at(0)->begin == 0);
    CHECK(layout.lines.at(0)->end == 40);
    CHECK(layout.lines.at(1)->begin == 40);
    // Below the float, and above one that comes later, nothing changes.
    CHECK(placesOf(around(p(words(39)), 300, middle, 40)) == placesOf(around(p(words(39)), 300, {})));
    CHECK(placesOf(around(p(words(26)), 300, {keep(100, 15, 100, 10)})) ==
          Texts{"0: 0-300", "10: 0-100 200-300", "20: 0-100 200-250"});
}

TEST_CASE("text stays on the sides that the float says") {
    const auto beside = [](WrapSide side, double x) {
        return placesOf(around(p(words(4)), 400, {keep(x, 0, 100, 10, side)})).at(0);
    };
    CHECK(beside(WrapSide::Both, 80) == "0: 0-75 180-205");
    CHECK(beside(WrapSide::Left, 80) == "0: 0-75");
    CHECK(beside(WrapSide::Right, 80) == "0: 180-280");
    CHECK(beside(WrapSide::Largest, 80) == "0: 180-280");
    CHECK(beside(WrapSide::Largest, 210) == "0: 0-100");
    Exclusion across = keep(80, 0, 100, 25);
    across.isAcross = true;
    CHECK(placesOf(around(p(words(4)), 400, {across})) == Texts{"25: 0-100"});
}

TEST_CASE("no text is in a part of a line under an inch, nor is a word broken there") {
    CHECK(placesOf(around(p(words(3)), 300, {keep(71, 0, 150, 10)})) == Texts{"0: 221-296"});
    CHECK(placesOf(around(p(words(3)), 300, {keep(71, 0, 160, 10)})) == Texts{"10: 0-75"});
    // A region that is narrower itself is used, but not a part of it.
    CHECK(placesOf(around(p(words(1)), 50, {})) == Texts{"0: 0-25"});
    CHECK(placesOf(around(p(words(1)), 50, {keep(40, 0, 10, 25)})) == Texts{"25: 0-25"});
    // A word of 100 points has no room in the left part, but in the right one.
    const std::u16string wide(20, u'x');
    CHECK(placesOf(around(p(wide), 300, {keep(80, 0, 100, 10)})) == Texts{"0: 180-280"});
    CHECK(placesOf(around(p(wide), 300, {keep(80, 0, 130, 10)})) == Texts{"10: 0-100"});
    // One that no line holds is broken where no float is.
    CHECK(placesOf(around(p(std::u16string(70, u'x')), 300, {keep(100, 0, 100, 10)})) ==
          Texts{"10: 0-300", "20: 0-50"});
}

TEST_CASE("several floats beside one line leave several parts, and lines go below the lowest one") {
    const std::vector<Exclusion> two{keep(80, 0, 20, 10), keep(200, 0, 20, 20)};
    CHECK(placesOf(around(p(words(24)), 320, two)) ==
          Texts{"0: 0-75 100-200 220-320", "10: 0-200 220-320", "20: 0-25"});
    // Floats that leave no part, one below the other.
    std::vector<Exclusion> tower;
    tower.reserve(40);
    for (int i = 0; i < 40; ++i)
        tower.push_back(keep(0, 10 * i, 290, 15));
    CHECK(placesOf(around(p(words(3)), 300, tower)) == Texts{"405: 0-75"});
}

TEST_CASE("from right to left the text begins at the right of a float, and the parts stay in order") {
    ParagraphProps props = only(&ParagraphProps::rightToLeft, true);
    const std::vector<Exclusion> middle{keep(100, 0, 100, 10)};
    std::u16string text;
    for (int i = 0; i < 10; ++i)
        text += u"\u05D0\u05D1\u05D2\u05D3 ";
    const ParagraphLayout layout = around(with(props, p(text)), 300, middle);
    CHECK(placesOf(layout) == Texts{"0: 0-100 200-300", "10: 250-300"});
    CHECK(layout.lines.at(0)->parts.at(1).begin == 0);
    CHECK(layout.lines.at(0)->parts.at(0).begin == 20);
    CHECK(layout.lines.at(0)->start == pt(300));
}

TEST_CASE("each part of a line is aligned and justified alone") {
    const std::vector<Exclusion> middle{keep(110, 0, 80, 10)};
    // Four words on the left, whose last space reaches over the end, and two on the right.
    CHECK(placesOf(around(with(aligned(Alignment::End), p(u"abcd abcd abcd abcd abcd abcd")), 300, middle)) ==
          Texts{"0: 15-115 255-300"});
    const ParagraphLayout wide = around(
        with(aligned(Alignment::Justify), p(u"abcdefghi abcdefghi abcdefghi abcdefghi abc")), 300, middle);
    // The spaces between two words take what is left: 110 - 95 in both parts.
    CHECK(placesOf(wide) == Texts{"0: 0-115 190-305", "10: 0-15"});
    CHECK(wide.lines.at(0)->parts.at(0).glyphs.clusters.at(10).x == pt(65));
}

TEST_CASE("indents and hanging labels count from the float") {
    ParagraphProps hanging;
    hanging.indentStart = pt(20);
    hanging.indentFirstLine = pt(-20);
    CHECK(placesOf(around(with(hanging, p(words(18))), 200, {keep(0, 0, 80, 20)})) ==
          Texts{"0: 80-205", "10: 100-200", "20: 20-195", "30: 20-70"});
    ParagraphProps first = only(&ParagraphProps::indentFirstLine, pt(10));
    CHECK(placesOf(around(with(first, p(words(10))), 200, {keep(0, 0, 80, 10)})) ==
          Texts{"0: 90-190", "10: 0-150"});
}

TEST_CASE("a tab beside a float goes to a stop behind it, or to the next part") {
    ParagraphProps props;
    props.tabs = std::vector<TabStop>{{pt(60), TabKind::Start, {}}, {pt(250), TabKind::Start, {}}};
    // To 60, and then to 250, which is in the part on the right.
    CHECK(placesOf(around(with(props, p(u"a\tb\tc")), 300, {keep(100, 0, 100, 10)})) ==
          Texts{"0: 0-5 5-60 60-65 200-250 250-255"});
}

TEST_CASE("a line that gets higher beside a float keeps clear of the next one") {
    // The picture in the line makes it 30 high, so it touches the second float too.
    const Paragraph text = p({r(u"ab "), image(20, 30), r(u" cd")});
    CHECK(placesOf(around(text, 300, {keep(100, 20, 100, 20)})) == Texts{"0: 0-15 15-35 35-50"});
    CHECK(placesOf(around(text, 300, {keep(0, 0, 100, 10), keep(0, 20, 250, 20)})) ==
          Texts{"40: 0-15 15-35 35-50"});
    CHECK(placesOf(around(text, 300, {keep(0, 0, 100, 10), keep(0, 20, 150, 20)})) ==
          Texts{"0: 150-165 165-185 185-200"});
}

TEST_CASE("the place of a float in the text takes no room and breaks no word") {
    const ParagraphLayout layout = around(p({r(u"abcd ab"), floating(50, 50), r(u"cd")}), 35, {});
    CHECK(placesOf(layout) == Texts{"0: 0-25", "10: 0-10 10-10 10-20"});
    CHECK(layout.lines.at(1)->parts.at(1).kind == LinePart::Kind::Anchor);
    CHECK(layout.lines.at(1)->height == pt(10));
    // It goes with the text behind it, also if that is too wide for the line.
    CHECK(placesOf(around(p({r(u"abcd "), floating(50, 50), r(u"abcd")}), 35, {})) ==
          Texts{"0: 0-25", "10: 0-0 0-20"});
    CHECK(placesOf(around(p({floating(50, 50), image(60, 20), r(u"a")}), 35, {})) ==
          Texts{"0: 0-0 0-60", "22: 0-5"});
    CHECK(placesOf(around(p({floating(50, 50)}), 35, {})) == Texts{"0: 0-0"});
}

TEST_CASE("lines beside floats end where the region does") {
    CHECK(around(p(words(400)), 100, {keep(0, 0, 10, 10)}, 0, 50).lines.size() == 8);
    CHECK(around(p(words(4)), 100, {keep(0, 0, 100, 500)}, 0, 50).lines.size() == 1);
    CHECK(around(p(words(4)), 100, {keep(0, 0, 100, 500)}, 0, 50).lines.at(0)->above > pt(50));
}

TEST_CASE("beside no float, all lines are as they are without") {
    std::mt19937 random(20); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    static constexpr Alignment kinds[] = {Alignment::Start, Alignment::Center, Alignment::End,
                                          Alignment::Justify, Alignment::Distribute};
    for (int round = 0; round < 400; ++round) {
        std::u16string text;
        for (std::size_t i = pick(40); i > 0; --i)
            text += pick(9) == 0 ? u"\t" : pick(12) == 0 ? u"\n" : std::u16string(pick(12), u'x') + u" ";
        ParagraphProps props = aligned(kinds[pick(5)]);
        props.rightToLeft = pick(2) == 0;
        props.indentStart = pt(static_cast<double>(pick(60)) - 10);
        props.indentFirstLine = pt(static_cast<double>(pick(60)) - 30);
        props.indentEnd = pt(static_cast<double>(pick(20)));
        const double width = 20 + static_cast<double>(pick(200));
        const Document document = doc(with(props, p(text)));
        FakeShaper shaper;
        const ParagraphLayout plain = broken(document, shaper, pt(width)).layout;
        const ParagraphLayout beside =
            around(get<Paragraph>(body(document), 0), width, {keep(-100, 20'000, 900, 5)}, 0, 1'000'000);
        CAPTURE(round);
        REQUIRE(plain.lines.size() == beside.lines.size());
        for (std::size_t i = 0; i < plain.lines.size(); ++i)
            REQUIRE(*plain.lines[i] == *beside.lines[i]);
    }
}
