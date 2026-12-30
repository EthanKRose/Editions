#include "support/columns.h"

#include "support/boxes.h"
#include "support/fields.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// Text in the columns of one section, and balanced columns.

using namespace de;
using namespace de::test;

namespace {

Piece columnBreak() { return obj(Break{BreakKind::Column}); }
Piece pageBreak() { return obj(Break{}); }

ParagraphProps keepNext() { return only(&ParagraphProps::keepWithNext, true); }
ParagraphProps keepLines() { return only(&ParagraphProps::keepLinesTogether, true); }

// The columns of the only band of the first page: x and width from the margin.
std::vector<std::pair<double, double>> widthsOf(const SectionProps& section) {
    std::vector<std::pair<double, double>> result;
    const LayoutState state = laidOut(inSection(doc(p(u"a")), section));
    for (const BodyColumn& each : state.pages.at(0)->columns)
        result.emplace_back(toPoints(each.rect.x) - 10, toPoints(each.rect.width));
    return result;
}
using Widths = std::vector<std::pair<double, double>>;

SectionProps given(std::vector<Column> columns, SectionProps result = section()) {
    result.unequalColumns = std::move(columns);
    return result;
}

// The section, and one below it on the same page, so that the first one is balanced.
template <class... Parts> Document balanced(const SectionProps& props, Paragraph last, Parts... before) {
    return inSection(doc(std::move(before)..., ending(props, std::move(last)), named('z', 1)), continuous());
}

} // namespace

TEST_CASE("text fills one column after the other, and then the next page") {
    const LayoutState state = laidOut(inSection(doc(named('a', 7), named('b', 5)), columned(2)));
    CHECK(columnsOn(state) == Texts{"a1 a2 a3 a4 a5 | a6 a7 b1 b2 b3", "b4 b5 |"});
    const PageLayout& page = *state.pages[0];
    REQUIRE(page.columns.size() == 2);
    CHECK(page.columns[0].rect == Rect{pt(10), pt(10), pt(45), pt(50)});
    CHECK(page.columns[1].rect == Rect{pt(65), pt(10), pt(45), pt(50)});
    CHECK(page.items.at(1).origin == Point{pt(65), pt(10)});
    CHECK(page.items.at(1).width == pt(45));
    CHECK(page.items.at(2).origin == Point{pt(65), pt(30)});
    CHECK(page.body.rect.width == pt(100));
    CHECK(state.pages[1]->start.offset == state.pages[1]->items.at(0).fragment->lines.at(0).line->begin);
    // One column is the whole body.
    CHECK(laidOut(pages(p())).pages.at(0)->columns == std::vector{BodyColumn{page.body.rect}});
}

TEST_CASE("columns are as wide as each other, or as the section says") {
    CHECK(widthsOf(columned(2)) == Widths{{0, 45}, {55, 45}});
    CHECK(widthsOf(columned(4)) == Widths{{0, 17.5}, {27.5, 17.5}, {55, 17.5}, {82.5, 17.5}});
    SectionProps usual = columned(2);
    usual.columnSpacing = {};
    CHECK(widthsOf(usual) == Widths{{0, 32}, {68, 32}}); // half an inch apart
    CHECK(widthsOf(given({{pt(20), pt(5)}, {pt(50), pt(5)}, {pt(20), 0}})) ==
          Widths{{0, 20}, {25, 50}, {80, 20}});
    // They count instead of the number, and may leave room or stand out a little, as in Word.
    CHECK(widthsOf(given({{pt(20), pt(5)}, {pt(30), 0}}, columned(3))) == Widths{{0, 20}, {25, 30}});
    CHECK(widthsOf(given({{pt(50), pt(5)}, {pt(50), 0}})) == Widths{{0, 50}, {55, 50}});
}

TEST_CASE("a paragraph that goes on in a column of another width gets new lines there") {
    const std::u16string text = u"aaa bbb ccc ddd eee fff ggg hhh iii jjj kkk lll";
    const LayoutState state = laidOut(inSection(doc(p(text)), given({{pt(20), pt(10)}, {pt(70), 0}})));
    CHECK(columnsOn(state) == Texts{"aaa  bbb  ccc  ddd  eee  | fff ggg hhh  iii jjj kkk  lll"});
    CHECK(state.pages[0]->items.at(1).width == pt(70));
    // And on the next page those of the first column again.
    SectionProps low = given({{pt(20), pt(10)}, {pt(70), 0}}, section(100, 20));
    const LayoutState two = laidOut(inSection(doc(p(text)), low));
    CHECK(columnsOn(two) == Texts{"aaa  bbb  | ccc ddd eee  fff ggg hhh ", "iii  jjj  | kkk lll"});
    CHECK(two.pages[1]->start.offset == 32);
    CHECK(two.pages[1]->start.linesBefore == 4);
    // The label of a list and the first line are not made twice, and widows count over both.
    const ParagraphProps widows = only(&ParagraphProps::widowControl, true);
    CHECK(columnsOn(inSection(doc(named('x', 2), with(widows, p(u"aaa bbb ccc ddd"))), low)) ==
          Texts{"x1 x2 | aaa bbb ccc  ddd"});
}

TEST_CASE("a column break goes to the next column, and behind the last one to the next page") {
    CHECK(columnsOn(inSection(doc(p({r(u"a"), columnBreak(), r(u"b"), columnBreak(), r(u"c")}), p(u"d")),
                              columned(2))) == Texts{"a | b", "c d |"});
    CHECK(columnsOn(inSection(doc(p({r(u"a"), columnBreak()}), p(u"b")), columned(3))) == Texts{"a | b |"});
    CHECK(columnsOn(inSection(doc(p({r(u"a"), columnBreak()}), p(u"b")), section())) == Texts{"a", "b"});
    // Two of them leave a column with an empty line.
    CHECK(columnsOn(inSection(doc(p({r(u"a"), columnBreak(), columnBreak(), r(u"b")})), columned(3))) ==
          Texts{"a |  | b"});
}

TEST_CASE("a page break leaves the other columns of the page empty") {
    CHECK(columnsOn(inSection(doc(p({r(u"a"), pageBreak(), r(u"b")})), columned(2))) == Texts{"a |", "b |"});
    const ParagraphProps before = only(&ParagraphProps::pageBreakBefore, true);
    CHECK(columnsOn(inSection(doc(p(u"a"), with(before, p(u"b"))), columned(2))) == Texts{"a |", "b |"});
    // Also at the top of a column, but not on an empty page.
    CHECK(columnsOn(inSection(doc(p({r(u"a"), columnBreak()}), with(before, p(u"b"))), columned(2))) ==
          Texts{"a |", "b |"});
    CHECK(columnsOn(inSection(doc(p({r(u"a"), pageBreak()}), with(before, p(u"b"))), columned(2))) ==
          Texts{"a |", "b |"});
}

TEST_CASE("the rules for keeping together hold at the end of a column") {
    const auto two = [](auto... parts) {
        return columnsOn(inSection(doc(std::move(parts)...), columned(2)));
    };
    CHECK(two(named('a', 4), named('b', 1, keepNext()), named('c', 2)) == Texts{"a1 a2 a3 a4 | b1 c1 c2"});
    CHECK(two(named('a', 3), named('b', 3, keepLines())) == Texts{"a1 a2 a3 | b1 b2 b3"});
    CHECK(two(named('a', 4), named('b', 4, only(&ParagraphProps::widowControl, true))) ==
          Texts{"a1 a2 a3 a4 | b1 b2 b3 b4"});
    // Where no break is allowed, the column is full.
    CHECK(two(named('a', 7, keepLines())) == Texts{"a1 a2 a3 a4 a5 | a6 a7"});
    // The last column gives what does not fit to the next page.
    CHECK(two(named('a', 5), named('b', 4), named('c', 2, keepLines())) ==
          Texts{"a1 a2 a3 a4 a5 | b1 b2 b3 b4", "c1 c2 |"});
}

TEST_CASE("space before a paragraph and borders at the top of a column") {
    ParagraphProps props;
    props.spaceBefore = pt(10);
    const auto tops = [](const Document& document) {
        std::vector<double> result;
        const LayoutState state = laidOut(document);
        for (const PlacedFragment& item : state.pages.at(0)->items)
            result.push_back(toPoints(item.origin.y) - 10);
        return result;
    };
    CHECK(tops(inSection(doc(named('a', 5), with(props, p(u"b"))), columned(2))) ==
          std::vector<double>{0, 0});
    // Behind a break it is kept.
    CHECK(tops(inSection(doc(p({r(u"a"), columnBreak()}), with(props, p(u"b"))), columned(2))) ==
          std::vector<double>{0, 10});
    // A box goes on in the next column.
    const LayoutState boxes = laidOut(inSection(doc(with(boxed(), named('a', 6))), columned(2)));
    REQUIRE(boxes.pages.at(0)->items.size() == 2);
    const auto box = [&](std::size_t item) {
        return boxes.pages[0]->items[item].fragment->box.value_or(ParagraphBox());
    };
    CHECK(box(0).rect == Rect{pt(-5), pt(-5), pt(55), pt(45)});
    CHECK(box(0).bottom == Border{});
    CHECK(box(1).goesOn);
    CHECK(box(1).rect == Rect{pt(-5), 0, pt(55), pt(25)});
}

TEST_CASE("a line stands between columns that have text") {
    SectionProps props = columned(3);
    props.columnSeparator = true;
    // In the middle of the gap, as high as the longest column.
    const LayoutState state = laidOut(inSection(doc(named('a', 7)), props));
    REQUIRE(state.pages.at(0)->lines.size() == 1);
    const TableLine& line = state.pages[0]->lines[0];
    CHECK_FALSE(line.isAcross);
    CHECK(line.border.style == BorderStyle::Single);
    CHECK(line.rect.width == pt(0.5));
    CHECK(line.rect.height == pt(50));
    CHECK(line.rect.y == pt(10));
    const std::vector<BodyColumn>& columns = state.pages[0]->columns;
    CHECK(line.rect.x + line.rect.width / 2 ==
          (columns[0].rect.x + columns[0].rect.width + columns[1].rect.x) / 2);
    CHECK(laidOut(inSection(doc(named('a', 12)), props)).pages.at(0)->lines.size() == 2);
    CHECK(laidOut(inSection(doc(named('a', 5)), props)).pages.at(0)->lines.empty());
    CHECK(laidOut(inSection(doc(named('a', 12)), columned(3))).pages.at(0)->lines.empty());
    // Balanced columns have a shorter one.
    CHECK(laidOut(balanced(props, named('a', 6))).pages.at(0)->lines.at(1).rect.height == pt(20));
}

TEST_CASE("the columns of a section that ends on the page are as high as each other") {
    const SectionProps two = columned(2), three = columned(3);
    CHECK(columnsOn(balanced(two, named('a', 4))) == Texts{"a1 a2 | a3 a4 / z1"});
    CHECK(columnsOn(balanced(two, named('a', 5))) == Texts{"a1 a2 a3 | a4 a5 / z1"});
    CHECK(columnsOn(balanced(three, named('a', 7))) == Texts{"a1 a2 a3 | a4 a5 a6 | a7 / z1"});
    CHECK(columnsOn(balanced(three, named('a', 1))) == Texts{"a1 | | / z1"});
    // What was on earlier pages does not count.
    CHECK(columnsOn(balanced(two, named('a', 12))) ==
          Texts{"a1 a2 a3 a4 a5 | a6 a7 a8 a9 a10", "a11 | a12 / z1"});
    const LayoutState state = laidOut(balanced(two, named('a', 5)));
    const std::vector<BodyColumn>& columns = state.pages.at(0)->columns;
    REQUIRE(columns.size() == 3);
    CHECK(columns[0] == BodyColumn{{pt(10), pt(10), pt(45), pt(30)}, 0});
    CHECK(columns[1] == BodyColumn{{pt(65), pt(10), pt(45), pt(30)}, 0});
    CHECK(columns[2] == BodyColumn{{pt(10), pt(40), pt(100), pt(20)}, 1});
}

TEST_CASE("only a continuous break balances columns") {
    const Document next = inSection(doc(ending(columned(2), named('a', 4)), named('z', 1)), section());
    CHECK(columnsOn(next) == Texts{"a1 a2 a3 a4 |", "z1"});
    CHECK(columnsOn(inSection(doc(named('a', 4)), columned(2))) == Texts{"a1 a2 a3 a4 |"}); // nor the end
}

TEST_CASE("balanced columns keep to breaks and to what is kept together") {
    const SectionProps two = columned(2);
    CHECK(columnsOn(balanced(two, named('b', 1), p({r(u"a"), columnBreak()}))) == Texts{"a | b1 / z1"});
    CHECK(columnsOn(balanced(two, p({r(u"a\nb\nc"), columnBreak(), r(u"d")}))) == Texts{"a b c | d / z1"});
    // Lower columns would have to part them.
    CHECK(columnsOn(balanced(two, named('b', 1), named('a', 3, keepLines()))) == Texts{"a1 a2 a3 | b1 / z1"});
    CHECK(columnsOn(balanced(two, named('c', 1), named('a', 1), named('b', 1, keepNext()))) ==
          Texts{"a1 | b1 c1 / z1"});
    // A page break before the first paragraph leaves nothing empty, and so does not count.
    CHECK(columnsOn(
              balanced(two, named('b', 2), named('a', 2, only(&ParagraphProps::pageBreakBefore, true)))) ==
          Texts{"a1 a2 | b1 b2 / z1"});
    // Nothing can be parted: the first column has all.
    CHECK(columnsOn(balanced(two, named('a', 4, keepLines()))) == Texts{"a1 a2 a3 a4 | / z1"});
}

TEST_CASE("balanced columns of other widths") {
    const SectionProps props = given({{pt(20), pt(10)}, {pt(70), 0}});
    CHECK(columnsOn(balanced(props, p(u"aaa bbb ccc ddd eee fff ggg hhh"))) ==
          Texts{"aaa  bbb  | ccc ddd eee  fff ggg hhh / z1"});
}

TEST_CASE("tables go on in the next column, below their header rows") {
    const Table table =
        fixedTable({20, 20}, with(headerRow(), row(cell(p(u"h")), cell(p(u"i")))),
                   row(cell(named('a', 2)), cell(p(u"b"))), row(cell(named('c', 3)), cell(p(u"d"))));
    const LayoutState state = laidOut(inSection(doc(table, p(u"e")), columned(2)));
    CHECK(columnsOn(state) == Texts{"h i a1 a2 b c1 c2 d | h* i* c3 e"});
    const PageLayout& page = *state.pages[0];
    CHECK(page.cells.back().inColumn == 1);
    CHECK(page.cells.back().rect.x == pt(65 + 20));
    CHECK(columnsOn(balanced(columned(2), p(u"e"), table)) == Texts{"h i a1 a2 b c1 d | h* i* c2 c3 e / z1"});
    // A table asks for no more than the narrowest column has.
    TableProps props = bare();
    props.fixedLayout = {};
    const LayoutState narrow = laidOut(
        inSection(doc(tableOf(props, {}, row(cell(p(u"aaa aaa aaa aaa")), cell(p(u"bbb bbb bbb bbb")))), p()),
                  given({{pt(50), pt(10)}, {pt(40), 0}})));
    const CellBox& last = narrow.pages.at(0)->cells.at(1);
    CHECK(last.rect.x + last.rect.width == pt(10 + 40));
}

TEST_CASE("a repeated header keeps its note numbers when the columns are filled again") {
    const Piece note = obj(NoteRef{{2}, false});
    const Table first = fixedTable({20}, with(headerRow(), row(cell(p({note})))), row(cell(named('a', 9))),
                                   row(cell(named('b', 3))));
    const Table second = fixedTable({20}, row(cell(p({note}))), row(cell(p(u"c"))));
    const LayoutState state = laidOut(balanced(columned(2), p(u"d"), first, p(), second));
    std::u16string marks;
    for (const Ref<PageLayout>& page : state.pages)
        for (const PlacedFragment& item : page->items)
            for (const LinePart& part : item.fragment->lines.at(0).line->parts)
                if (!part.shown.empty() && item.fragment->content->items.size() == 1)
                    marks += part.shown + (item.isRepeated ? u"* " : u" ");
    CHECK(std::string(marks.begin(), marks.end()) == "1 1* 2 ");
}

TEST_CASE("notes are numbered through all columns, however often these are filled") {
    const Piece note = obj(NoteRef{{2}, false});
    const LayoutState state = laidOut(balanced(columned(2), p({note}), p({note}), p({note}), p({note})));
    std::u16string marks;
    for (const PlacedFragment& item : state.pages.at(0)->items)
        for (const LinePart& part : item.fragment->lines.at(0).line->parts)
            marks += part.shown;
    CHECK(marks == u"1234");
}
