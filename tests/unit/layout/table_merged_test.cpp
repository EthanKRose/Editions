#include "layout/geometry.h"
#include "support/fields.h"
#include "support/tables.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Cells merged from top to bottom, on pages with five lines of text (support/tables.h).
namespace de::test::merged_layout {

namespace {

using Pages = std::vector<std::string>;

template <class... Parts> LayoutState on(Parts... parts) { return laidOut(pages(std::move(parts)...)); }

Paragraph letters(char16_t letter, int lines = 1) {
    std::u16string text(1, letter);
    for (int i = 1; i < lines; ++i)
        text += {u'\n', letter};
    return p(text);
}
Cell lettered(char16_t letter, int lines = 1) { return cell(letters(letter, lines)); }

CellProps merged(VerticalMerge merge) { return only(&CellProps::verticalMerge, merge); }
Cell start(Cell cell) { return with(merged(VerticalMerge::Start), std::move(cell)); }
Cell rest() { return with(merged(VerticalMerge::Continue), cell(p(u"-"))); } // whose text is hidden

// A merged cell with so many lines of `a`, beside rows of the letters from `b` on with so many lines.
Table beside(int merged, const std::vector<int>& rows, const RowProps& props = {}) {
    Table result = fixedTable({20, 20});
    for (std::size_t i = 0; i < rows.size(); ++i)
        result.rows.push_back(ref(with(props, row(i == 0 ? start(lettered(u'a', merged)) : rest(),
                                                  lettered(static_cast<char16_t>(u'b' + i), rows[i])))));
    return result;
}
std::string lines(char letter, int count, int x = 0, int y = 0) {
    std::string result;
    for (int i = 0; i < count; ++i)
        result += (i > 0 ? "  " : "") + std::string(1, letter) + " " + std::to_string(x) + "," +
                  std::to_string(y + 10 * i);
    return result;
}

} // namespace

TEST_CASE("the text of a merged cell goes on beside its rows on the next page") {
    const LayoutState state = on(beside(8, {3, 3}), p(u"z"));
    CHECK(linesOn(state) == Pages{lines('a', 5) + "  " + lines('b', 3, 20) + "  " + lines('c', 2, 20, 30),
                                  lines('a', 3) + "  c 20,0  z 0,30"});
    CHECK(shown::cells(*state.pages.at(0)) == "0,0 20x50  20,0 20x30  20,30 20x20");
    CHECK(shown::cells(*state.pages.at(1)) == "0,0 20x30  20,0 20x30");
}

TEST_CASE("a page that ends between merged rows ends the text of the merged cell there") {
    const LayoutState state = on(beside(7, {2, 2, 2, 2}, wholeRow()), p(u"z"));
    CHECK(linesOn(state) ==
          Pages{lines('a', 4) + "  " + lines('b', 2, 20) + "  " + lines('c', 2, 20, 20),
                lines('a', 3) + "  " + lines('d', 2, 20) + "  " + lines('e', 2, 20, 20) + "  z 0,40"});
    const CellBox &first = state.pages.at(0)->cells.at(0), &second = state.pages.at(1)->cells.at(0);
    CHECK((first.row == 0 && first.rows == 2));
    CHECK((second.row == 2 && second.rows == 2));
    CHECK(shown::cells(*state.pages.at(1)) == "0,0 20x40  20,0 20x20  20,20 20x20");
    // All of its text was on the first page: the cell goes on, empty.
    const LayoutState less = on(beside(1, {2, 2, 2, 2}, wholeRow()), p(u"z"));
    CHECK(linesOn(less).at(1) == lines('d', 2, 20) + "  " + lines('e', 2, 20, 20) + "  z 0,40");
    CHECK(shown::cells(*less.pages.at(1)) == shown::cells(*state.pages.at(1)));
}

TEST_CASE("what the text of a merged cell needs more is added to its last row, over any number of pages") {
    const LayoutState state = on(beside(17, {1, 1}), p(u"z"));
    CHECK(linesOn(state) == Pages{lines('a', 5) + "  b 20,0  c 20,10", lines('a', 5), lines('a', 5),
                                  lines('a', 2) + "  z 0,20"});
    CHECK(shown::cells(*state.pages.at(1)) == "0,0 20x50  20,0 20x50");
    // The same if the rows are not to be split.
    CHECK(linesOn(on(beside(17, {1, 1}, wholeRow()), p(u"z"))) ==
          Pages{"a 0,0  b 20,0", lines('a', 5) + "  c 20,0", lines('a', 5), lines('a', 5), "a 0,0  z 0,10"});
}

TEST_CASE("a header repeats above a merged cell that goes on, unless a row needs its room") {
    const Row header = with(headerRow(), row(lettered(u'h'), lettered(u'i')));
    Table table = beside(7, {2, 2, 2, 2}, wholeRow());
    table.rows.insert(table.rows.begin(), ref(header));
    const std::string head = "h* 0,0  i* 20,0  ";
    CHECK(linesOn(on(table, p(u"z"))) ==
          Pages{"h 0,0  i 20,0  " + lines('a', 4, 0, 10) + "  " + lines('b', 2, 20, 10) + "  " +
                    lines('c', 2, 20, 30),
                head + lines('a', 3, 0, 10) + "  " + lines('d', 2, 20, 10) + "  " + lines('e', 2, 20, 30),
                "z 0,0"});
    // The last row is higher than a page, so the header gives way until the rest fits.
    Table high = beside(12, {1, 1});
    high.rows.insert(high.rows.begin(), ref(header));
    CHECK(linesOn(on(high, p(u"z"))) == Pages{"h 0,0  i 20,0  " + lines('a', 4, 0, 10) + "  b 20,10  c 20,20",
                                              lines('a', 5), head + lines('a', 3, 0, 10) + "  z 0,40"});
}

TEST_CASE("headers that are merged with the rows below them, or with one another") {
    // Over all rows: there is nothing that could repeat.
    Table all = beside(12, {1, 1, 1}, headerRow());
    CHECK(linesOn(on(all, p(u"z"))) ==
          Pages{lines('a', 5) + "  b 20,0  c 20,10  d 20,20", lines('a', 5), lines('a', 2) + "  z 0,20"});
    // The first row is a header, but its cell goes on below, and has too much text to repeat.
    Table reaching = beside(7, {1, 2, 2, 2}, wholeRow());
    reaching.rows[0] = ref(with(headerRow(), *reaching.rows[0]));
    CHECK(linesOn(on(reaching, p(u"z"))) ==
          Pages{lines('a', 5) + "  b 20,0  " + lines('c', 2, 20, 10) + "  " + lines('d', 2, 20, 30),
                lines('a', 2) + "  " + lines('e', 2, 20) + "  z 0,20"});
    // With less text it does, without the rows below, and the cell goes on under it.
    reaching = beside(2, {1, 2, 2, 2}, wholeRow());
    reaching.rows[0] = ref(with(headerRow(), *reaching.rows[0]));
    CHECK(linesOn(on(reaching, p(u"z"))) ==
          Pages{lines('a', 2) + "  b 20,0  " + lines('c', 2, 20, 10) + "  " + lines('d', 2, 20, 30),
                "a* 0,0  a* 0,10  b* 20,0  " + lines('e', 2, 20, 20) + "  z 0,40"});
    // Two headers with a merged cell repeat together.
    Table two = beside(2, {1, 1}, headerRow());
    for (int i = 0; i < 4; ++i)
        two.rows.push_back(ref(row(lettered(u'x'), lettered(u'y'))));
    CHECK(linesOn(on(two, p(u"z"))).at(1) == "a* 0,0  a* 0,10  b* 20,0  c* 20,10  x 0,20  y 20,20  z 0,30");
}

TEST_CASE("borders close a merged cell where the page ends in it") {
    Table table = beside(3, {1, 1, 1, 1, 1});
    table.props = ref(ruled(2));
    const LayoutState state = on(table, p());
    // Four rows of 12 and the line below them. The merged cell has no line between its rows, but at the
    // ends of the pages.
    CHECK(linesOn(state) ==
          Pages{"a 0,2  a 0,12  a 0,22  b 20,2  c 20,14  d 20,26  e 20,38", "f 20,2  . 0,14"});
    CHECK(shown::borders(*state.pages.at(0))
              .starts_with("-1,0 42x2  19,12 22x2  19,24 22x2  19,36 22x2  -1,48 42x2  -1,0 2x12  "));
    CHECK(shown::borders(*state.pages.at(1)).starts_with("-1,0 42x2  -1,12 42x2  "));
}

TEST_CASE("a merged cell has the look of its first cell on each page") {
    CellProps look = merged(VerticalMerge::Start);
    look.shading = Shading{ShadingPattern::Clear, 0, {}, {false, 0x00FF00}};
    look.marginTop = pt(5);
    look.verticalAlignment = VerticalAlignment::Bottom;
    Table table = beside(1, {2, 2, 2}, wholeRow());
    Row first = *table.rows[0];
    first.cells[0] = ref(with(look, lettered(u'a', 6)));
    table.rows[0] = ref(first);
    const LayoutState state = on(table, p(u"z"));
    // Its text begins at the top on each page, since it goes over the end of one.
    CHECK(linesOn(state) ==
          Pages{lines('a', 3, 0, 5) + "  " + lines('b', 2, 20) + "  " + lines('c', 2, 20, 20),
                lines('a', 3, 0, 5) + "  " + lines('d', 2, 20) + "  z 0,35"});
    for (const Ref<PageLayout>& page : state.pages)
        CHECK(page->cells.at(0).shading == look.shading);
}

TEST_CASE("merged cells of different lengths beside each other") {
    // a a c     a: rows 1 to 3; b: rows 2 to 4
    const auto start = [](char16_t letter, int lines) {
        return with(merged(VerticalMerge::Start), lettered(letter, lines));
    };
    const Table table =
        fixedTable({20, 20, 20}, row(start(u'a', 6), lettered(u'x'), lettered(u'c', 2)),
                   row(rest(), start(u'b', 7), lettered(u'd', 2)), row(rest(), rest(), lettered(u'e', 2)),
                   row(lettered(u'y'), rest(), lettered(u'f', 2)));
    CHECK(linesOn(on(table, p(u"z"))) ==
          Pages{lines('a', 5) + "  x 20,0  " + lines('c', 2, 40) + "  " + lines('b', 3, 20, 20) + "  " +
                    lines('d', 2, 40, 20) + "  e 40,40",
                "a 0,0  " + lines('b', 4, 20) + "  e 40,0  y 0,10  " + lines('f', 2, 40, 10) + "  z 0,40"});
}

TEST_CASE("a line of a merged cell that is higher than the page") {
    const Paragraph tall = p({r(u"a", only(&RunProps::size, pt(80)))});
    const Table table = fixedTable({50, 20}, row(start(cell(tall, tall, p(u"b"))), lettered(u'c')),
                                   row(rest(), lettered(u'd')));
    CHECK(linesOn(on(table, p(u"z"))) == Pages{"a 0,0  c 50,0", "a 0,0  d 50,0", "b 0,0  z 0,10"});
}

TEST_CASE("merged rows whose height never fits are cut to the page") {
    for (const HeightRule rule : {HeightRule::AtLeast, HeightRule::Exactly}) {
        const LayoutState state = on(p(u"x"), beside(1, {1, 1}, rowHeight(400, rule)), p(u"z"));
        CHECK(linesOn(state) == Pages{"x 0,0", "a 0,0  b 20,0", "c 20,0", "z 0,0"});
        CHECK(shown::cells(*state.pages.at(1)) == "0,0 20x50  20,0 20x50");
    }
}

TEST_CASE("merged cells of a table in a cell go over pages too") {
    const LayoutState state =
        on(fixedTable({60, 20}, row(cell(beside(8, {3, 3}), p(u"q")), lettered(u'r'))), p(u"z"));
    CHECK(linesOn(state) ==
          Pages{lines('a', 5) + "  " + lines('b', 3, 20) + "  " + lines('c', 2, 20, 30) + "  r 60,0",
                lines('a', 3) + "  c 20,0  q 0,30  z 0,40"});
}

TEST_CASE("broken merges show all their text once") {
    // In the first row and below a cell of another width there is nothing to go on from.
    const Table table =
        fixedTable({20, 20}, row(with(merged(VerticalMerge::Continue), lettered(u'a', 4)), lettered(u'b')),
                   row(with(merged(VerticalMerge::Continue), lettered(u'-')), lettered(u'c', 5)),
                   row(with(
                       [] {
                           CellProps wide = merged(VerticalMerge::Continue);
                           wide.gridSpan = 7; // beyond the grid
                           return wide;
                       }(),
                       lettered(u'd', 2))));
    CHECK(linesOn(on(table, p(u"z"))) == Pages{lines('a', 4) + "  b 20,0  " + lines('c', 4, 20, 10),
                                               "c 20,0  " + lines('d', 2, 0, 10) + "  z 0,30"});
}

TEST_CASE("a cell merged over very many rows and pages takes no longer than its rows") {
    // Going up to its start again on each page took minutes here.
    Table table = fixedTable({20});
    for (int i = 0; i < 10'000; ++i)
        table.rows.push_back(ref(row(i == 0 ? start(lettered(u'a', 3)) : rest())));
    const LayoutState state = on(table, p(u"z"));
    CHECK(state.pages.size() == 2001);
    CHECK(linesOn(state).front() == lines('a', 3));
    CHECK(linesOn(state).back() == "z 0,0");
}

TEST_CASE("many merged cells beside each other in a table in a cell take no longer than their rows") {
    // Looking for each among all took the square of their number. All rows are laid out in one go here.
    constexpr int columns = 1'000;
    Table table;
    table.props = ref(only(&TableProps::fixedLayout, true));
    table.grid.assign(columns, pt(0.1));
    for (int i = 0; i < 100; ++i) {
        Row each;
        for (int j = 0; j < columns; ++j)
            each.cells.push_back(ref(i == 0 || (i + j) % 2 == 0 ? start(lettered(u'a')) : rest()));
        table.rows.push_back(ref(std::move(each)));
    }
    const LayoutState state = on(fixedTable({100}, row(cell(std::move(table), p(u"q")))), p(u"z"));
    CHECK(state.pages.size() == 21);
    CHECK(linesOn(state).back().ends_with("z 0,10"));
}

TEST_CASE("notes in and behind merged cells have their numbers on all pages") {
    const auto note = [] { return p({r(u"a\n"), obj(NoteRef{{2}, false})}); };
    // The cell over all rows ends in the first note.
    Table table = beside(1, {1, 1, 1});
    table.rows[0] =
        ref(row(start(cell(p({r(u"a\na\na\na\na\na\n"), obj(NoteRef{{2}, false})}))), cell(note())));
    table.rows[1] = ref(row(rest(), cell(note())));
    table.rows[2] = ref(row(rest(), cell(note())));
    const LayoutState state = on(table, note()); // whose text is missing, so that it takes no room
    std::string numbers;
    for (const Ref<PageLayout>& page : state.pages)
        for (const PlacedFragment& item : page->items)
            for (const PlacedLine& line : item.fragment->lines)
                for (const LinePart& part : line.line->parts)
                    for (const char16_t each : part.shown)
                        numbers += static_cast<char>(each);
    CHECK(numbers == "23145"); // the first is on the second page
}

TEST_CASE("numbered notes in merged rows count on") {
    const auto noted = [] { return p({obj(NoteRef{{2}, false})}); };
    const LayoutState state =
        on(fixedTable({40, 40}, row(start(cell(noted(), letters(u'a', 5), noted())), cell(noted())),
                      row(rest(), cell(noted())), row(rest(), cell(noted()))),
           noted(), story(StoryKind::Footnote, p(u"note")));
    std::u16string marks;
    for (const Ref<PageLayout>& page : state.pages)
        for (const PlacedFragment& item : page->items)
            if (item.fragment->content->text.size() == 1)
                for (const LinePart& part : item.fragment->lines.at(0).line->parts)
                    marks += part.shown;
    CHECK(marks == u"134526"); // the second one is on the next page
}

} // namespace de::test::merged_layout
