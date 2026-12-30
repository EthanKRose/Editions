#include "layout/geometry.h"

#include "support/carets.h"
#include "support/columns.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Clicks, keys and selections over columns. The body of a page is 100 by 50 points at 10, 10.

using namespace de;
using namespace de::test;

namespace {

using enum Affinity;

// The text of the line with the caret, and how many letters are before it there: "a3+1".
std::string lineAt(const LayoutState& state, const Caret& caret) {
    const PageRect place = found(Geometry(state).caretRect(caret));
    for (const PlacedFragment& item : state.pages.at(place.page)->items)
        for (const PlacedLine& line : item.fragment->lines)
            if (item.fragment->block == caret.position.block && item.origin.y + line.y == place.rect.y &&
                item.origin.x <= place.rect.x && place.rect.x <= item.origin.x + item.width)
                return shown::textOf(item, line) + '+' +
                       std::to_string((place.rect.x - item.origin.x) / pt(5));
    return "nowhere";
}
std::string click(const LayoutState& state, double x, double y, std::size_t page = 0) {
    return lineAt(state, found(Geometry(state).hitTest(page, {pt(x + 10), pt(y + 10)})));
}

// The lines that a key goes through until it has nowhere to go.
std::string keys(const LayoutState& state, Caret caret, Move move, std::size_t most = 100) {
    const Geometry geometry(state);
    const Emu wanted = found(geometry.caretRect(caret)).rect.x;
    std::string result = lineAt(state, caret);
    for (std::size_t i = 0; i < most; ++i) {
        const Caret next = geometry.moveCaret(caret, move, wanted);
        if (next == caret)
            break;
        caret = next;
        result += ' ' + lineAt(state, caret);
    }
    return result;
}

// Two columns, balanced, "a1 a2 a3 | a4 a5", and one below: "b1 b2".
LayoutState twoSections() {
    return laidOut(inSection(doc(ending(columned(2), named('a', 5)), named('b', 2)), continuous()));
}

} // namespace

TEST_CASE("a click goes to the column that is closest") {
    const LayoutState state = twoSections();
    CHECK(click(state, 0, 5) == "a1+0");
    CHECK(click(state, 80, 5) == "a4+2");  // to the right of its text
    CHECK(click(state, 47, 15) == "a2+2"); // in the gap, beside the first
    CHECK(click(state, 53, 15) == "a5+0");
    CHECK(click(state, 80, 28) == "a5+2"); // below the shorter column
    CHECK(click(state, 80, -100) == "a4+2");
    CHECK(click(state, 300, 5) == "a4+2");
    CHECK(click(state, 80, 45) == "b2+2");
    CHECK(click(state, 80, 300) == "b2+2");
}

TEST_CASE("a click in a column without text goes to the text before it") {
    const LayoutState state = laidOut(inSection(doc(named('a', 3)), columned(3)));
    CHECK(click(state, 90, 5) == "a3+2");
    CHECK(click(state, 45, 45) == "a3+2");
    CHECK(click(state, 0, 45) == "a3+0");
}

TEST_CASE("a click on an empty page goes to the text before it") {
    const LayoutState state = laidOut(inSection(doc(ending(section(), named('a', 2)), named('b', 1)),
                                                starting(SectionStart::OddPage, section())));
    CHECK(click(state, 0, 5, 1) == "a2+0");
    CHECK(keys(state, {{{1}, 0}}, Move::Down) == "a1+0 a2+0 b1+0");
    CHECK(keys(state, {{{2}, 0}}, Move::Up) == "b1+0 a2+0 a1+0");
}

TEST_CASE("up and down go from the foot of a column to the head of the next") {
    const LayoutState state = twoSections();
    CHECK(keys(state, {{{1}, 1}}, Move::Down) == "a1+1 a2+1 a3+1 a4+1 a5+1 b1+1 b2+1");
    CHECK(keys(state, {{{2}, 4}}, Move::Up) == "b2+1 b1+1 a5+1 a4+1 a3+1 a2+1 a1+1");
    // To the next page too, and from one that starts in the last column.
    const LayoutState pages = laidOut(inSection(doc(named('a', 12)), columned(2, section(100, 20))));
    CHECK(columnsOn(pages) == Texts{"a1 a2 | a3 a4", "a5 a6 | a7 a8", "a9 a10 | a11 a12"});
    CHECK(keys(pages, {{{1}, 7}}, Move::Down) == "a3+1 a4+1 a5+1 a6+1 a7+1 a8+1 a9+1 a10+1 a11+1 a12+1");
    // Over columns that are empty.
    const LayoutState empty =
        laidOut(inSection(doc(ending(columned(3), named('a', 1)),
                              ending(continuous(columned(3)), named('b', 1)), named('c', 1)),
                          continuous()));
    CHECK(keys(empty, {{{1}, 0}}, Move::Down) == "a1+0 b1+0 c1+0");
    CHECK(keys(empty, {{{3}, 0}}, Move::Up) == "c1+0 b1+0 a1+0");
}

TEST_CASE("left, right and the ends of the document pass each column once") {
    const LayoutState state = twoSections();
    CHECK(keys(state, {{{1}, 7}}, Move::Right, 2) == "a3+1 a3+2 a4+0");
    CHECK(keys(state, {{{1}, 9}}, Move::Left, 1) == "a4+0 a3+2");
    CHECK(keys(state, {{{1}, 14}}, Move::Right, 1) == "a5+2 b1+0");
    // Each place is visited once, also in a paragraph that goes on in the next column in the middle of a
    // line.
    const LayoutState wrapped =
        laidOut(inSection(doc(p(std::u16string(120, u'x'))), columned(2, section(100, 20))));
    Caret caret{{{1}, 0}, After};
    const Geometry geometry(wrapped);
    std::uint32_t count = 0;
    for (Caret next = geometry.moveCaret(caret, Move::Right); next != caret;
         next = geometry.moveCaret(caret, Move::Right)) {
        REQUIRE(next.position.offset == caret.position.offset + 1);
        caret = next;
        ++count;
    }
    CHECK(count == 120);
    CHECK(geometry.moveCaret(caret, Move::DocumentStart).position.offset == 0);
}

TEST_CASE("a selection over columns has a rectangle for each line") {
    const LayoutState state = twoSections();
    const auto selected = [&state](Position from, Position to) {
        std::string result;
        for (const PageRect& each : Geometry(state).selectionRects({from, to}))
            result += std::to_string(static_cast<int>(toPoints(each.rect.x)) - 10) + ',' +
                      std::to_string(static_cast<int>(toPoints(each.rect.y)) - 10) + ' ';
        return result;
    };
    CHECK(selected({{1}, 3}, {{1}, 11}) == "0,10 0,20 55,0 ");
    CHECK(selected({{1}, 12}, {{2}, 1}) == "55,10 0,30 ");
}

TEST_CASE("a row that is split over columns of one page") {
    const Document document =
        inSection(doc(fixedTable({20, 20}, row(cell(named('a', 7)), cell(named('b', 6))),
                                 row(cell(named('c', 1)), cell(named('d', 1)))),
                      p(u"e")),
                  columned(2));
    const LayoutState state = laidOut(document);
    REQUIRE(columnsOn(state) == Texts{"a1 a2 a3 a4 a5 b1 b2 b3 b4 b5 | a6 a7 b6 c1 d1 e"});
    const auto at = [&state](std::size_t leaf, std::uint32_t offset) {
        return Position{state.leaves->all.at(leaf).id(), offset};
    };
    CHECK(keys(state, {at(0, 0)}, Move::Down) == "a1+0 a2+0 a3+0 a4+0 a5+0 a6+0 a7+0 c1+0 e+0");
    CHECK(keys(state, {at(3, 1)}, Move::Up) == "d1+1 b6+1 b5+1 b4+1 b3+1 b2+1 b1+1");
    CHECK(click(state, 80, 5) == "b6+1");
    // The text from the first cell to the end of the document, once each.
    std::size_t lines = 0;
    for (const PageRect& each : Geometry(state).selectionRects({at(0, 0), at(4, 1)}))
        lines += each.rect.height > 0 ? 1U : 0U;
    CHECK(lines == 7 + 6 + 2 + 1);
    // The end of the first cell is followed by the second one.
    CHECK(keys(state, {at(0, 20)}, Move::Right, 1) == "a7+2 b1+0");
    CHECK(keys(state, {at(0, 14)}, Move::Right, 1) == "a5+2 a6+0");
    CHECK(keys(state, {at(0, 15)}, Move::Left, 1) == "a6+0 a5+2");
}
