#include "support/tables.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using Pages = std::vector<std::string>;

template <class... Parts> LayoutState on(Parts... parts) { return laidOut(pages(std::move(parts)...)); }
template <class... Parts> PageLayout firstPage(Parts... parts) {
    return *on(std::move(parts)...).pages.at(0);
}

// Paragraphs whose lines all begin with this letter.
Paragraph letters(char16_t letter, int lines = 1) {
    std::u16string text(1, letter);
    for (int i = 1; i < lines; ++i)
        text += {u'\n', letter};
    return p(text);
}
Cell lettered(char16_t letter, int lines = 1) { return cell(letters(letter, lines)); }

CellProps merged(VerticalMerge merge) { return only(&CellProps::verticalMerge, merge); }

} // namespace

TEST_CASE("cells stand beside one another, and a row is as high as its highest cell") {
    const PageLayout page = firstPage(
        p(u"x"),
        fixedTable({20, 30}, row(lettered(u'a', 2), lettered(u'b')), row(lettered(u'c'), lettered(u'd'))),
        p(u"y"));
    CHECK(shown::lines(page) == "x 0,0  a 0,10  a 0,20  b 20,10  c 0,30  d 20,30  y 0,40");
    CHECK(shown::cells(page) == "0,10 20x20  20,10 30x20  0,30 20x10  20,30 30x10");
    CHECK(page.lines.empty());
    CHECK(page.items.at(1).cell == 0);
    CHECK(page.items.at(2).width == pt(30));
    CHECK(page.items.at(0).cell == noCell);
    CHECK(page.items.at(0).width == pt(100));
}

TEST_CASE("text is broken in the width of its cell, without the margins") {
    TableProps props = bare();
    props.marginStart = pt(3);
    props.marginEnd = pt(7);
    props.marginTop = pt(1);
    props.marginBottom = pt(2);
    const PageLayout page =
        firstPage(tableOf(props, {30, 20}, row(cell(p(u"ab cd ef")), cell(p(u"g")))), p());
    CHECK(shown::lines(page) == "a 3,1  c 3,11  e 3,21  g 33,1  . 0,33");
    CHECK(shown::cells(page) == "0,0 30x33  30,0 20x33");
    // Margins that are wider than the cell are none.
    props.marginEnd = pt(30);
    CHECK(shown::lines(firstPage(tableOf(props, {30, 20}, row(lettered(u'a'), lettered(u'b'))), p())) ==
          "a 0,1  b 30,1  . 0,13");
}

TEST_CASE("where a table stands in the region") {
    const auto cellsWith = [](TableProps props) {
        return shown::cells(
            firstPage(tableOf(std::move(props), {20, 30}, row(lettered(u'a'), lettered(u'b'))), p()));
    };
    TableProps props = bare();
    props.indent = pt(5);
    CHECK(cellsWith(props) == "5,0 20x10  25,0 30x10");
    props.alignment = Alignment::Center;
    CHECK(cellsWith(props) == "25,0 20x10  45,0 30x10");
    props.alignment = Alignment::End;
    CHECK(cellsWith(props) == "50,0 20x10  70,0 30x10");
    props.alignment = Alignment::Start;
    props.rightToLeft = true; // the first cell is on the right
    CHECK(cellsWith(props) == "75,0 20x10  45,0 30x10");
}

TEST_CASE("cells over several columns, and columns that a row leaves empty") {
    RowProps shifted = only(&RowProps::gridBefore, std::uint32_t{1});
    const PageLayout page = firstPage(
        fixedTable({10, 20, 30}, row(with(only(&CellProps::gridSpan, 2U), lettered(u'a')), lettered(u'b')),
                   with(shifted, row(with(only(&CellProps::gridSpan, 2U), lettered(u'c'))))),
        p());
    CHECK(shown::cells(page) == "0,0 30x10  30,0 30x10  10,10 50x10");
    CHECK(page.cells.at(2).row == 1);
    CHECK(page.cells.at(2).column == 1);
    CHECK(page.cells.at(2).columns == 2);
}

TEST_CASE("the height of a row, and where the text of a cell stands in it") {
    CellProps middle = only(&CellProps::verticalAlignment, VerticalAlignment::Center);
    CellProps bottom = only(&CellProps::verticalAlignment, VerticalAlignment::Bottom);
    PageLayout page = firstPage(
        fixedTable({20, 20, 20}, with(rowHeight(30), row(lettered(u'a'), with(middle, lettered(u'b')),
                                                         with(bottom, lettered(u'c'))))),
        p());
    CHECK(shown::lines(page) == "a 0,0  b 20,10  c 40,20  . 0,30");
    page = firstPage(fixedTable({20}, with(rowHeight(5), row(lettered(u'a')))), p());
    CHECK(shown::cells(page) == "0,0 20x10");
    CHECK_FALSE(page.cells.at(0).isClipped);
    page = firstPage(fixedTable({20}, with(rowHeight(5, HeightRule::Exactly), row(lettered(u'a')))), p());
    CHECK(shown::cells(page) == "0,0 20x5");
    CHECK(shown::lines(page) == "a 0,0  . 0,5");
    CHECK(page.cells.at(0).isClipped);
}

TEST_CASE("borders: those above a row take room in it, those beside a cell do not") {
    const PageLayout page = firstPage(
        tableOf(ruled(2), {20, 30}, row(lettered(u'a'), lettered(u'b')), row(lettered(u'c'), lettered(u'd'))),
        p());
    CHECK(shown::lines(page) == "a 0,2  b 20,2  c 0,14  d 20,14  . 0,26");
    CHECK(shown::cells(page) == "0,0 20x12  20,0 30x12  0,12 20x12  20,12 30x12");
    // Out to the outer edges of those beside, each line once.
    CHECK(shown::borders(page) == "-1,0 52x2  -1,12 52x2  -1,24 52x2  "
                                  "-1,0 2x12  19,0 2x12  49,0 2x12  -1,12 2x12  19,12 2x12  49,12 2x12");
}

TEST_CASE("which border shows where two cells meet") {
    const auto between = [](TableProps props, CellProps left, CellProps right) {
        const PageLayout page = firstPage(
            tableOf(std::move(props), {20, 20},
                    row(with(std::move(left), lettered(u'a')), with(std::move(right), lettered(u'b')))),
            p());
        for (const TableLine& line : page.lines)
            if (!line.isAcross && line.rect.x > pt(12) && line.rect.x < pt(40))
                return line.border;
        return Border();
    };
    const auto end = [](Border border) { return only(&CellProps::borderEnd, border); };
    const auto start = [](Border border) { return only(&CellProps::borderStart, border); };
    const Border none, thin = thick(1), wide = thick(3), dashed = thick(1, BorderStyle::Dashed),
                       red = thick(1, BorderStyle::Single, 0xFF0000),
                       green = thick(1, BorderStyle::Single, 0x00FF00);
    CHECK(between(bare(), {}, {}) == none);
    CHECK(between(ruled(1), {}, {}) == thin);
    CHECK(between(bare(), end(thin), {}) == thin);
    CHECK(between(bare(), {}, start(thin)) == thin);
    // That of a cell beats that of the table, also none, but not that of its neighbour.
    CHECK(between(ruled(4), end(thin), {}) == thin);
    CHECK(between(ruled(4), end(none), {}) == none);
    CHECK(between(ruled(4), end(none), start(thin)) == thin);
    // The style counts more than the width, then the width, the darker color, and the first.
    CHECK(between(bare(), end(wide), start(dashed)) == dashed);
    CHECK(between(bare(), end(thick(1, BorderStyle::Double)), start(dashed)).style == BorderStyle::Double);
    CHECK(between(bare(), end(thin), start(wide)) == wide);
    // Two lines of the third style weigh as much as one of the sixth. The first of them in the list wins.
    const Border two = thick(1, BorderStyle::Double, 0xFFFFFF), dotDash = thick(3, BorderStyle::DotDash);
    CHECK(between(bare(), end(dotDash), start(two)) == two);
    CHECK(between(bare(), end(two), start(dotDash)) == two);
    CHECK(between(bare(), end(green), start(red)) == red);
    CHECK(between(bare(), end(red), start(thin)) == thin); // automatic is black
}

TEST_CASE("borders between rows whose cells do not have the same columns") {
    const CellProps two = only(&CellProps::gridSpan, 2U);
    CellProps lined = only(&CellProps::borderTop, thick(4));
    const PageLayout page =
        firstPage(tableOf(ruled(2), {20, 20, 20}, row(with(two, lettered(u'a')), lettered(u'b')),
                          row(lettered(u'c'), with(lined, lettered(u'd')), lettered(u'e'))),
                  p());
    // The highest line makes the room.
    CHECK(shown::lines(page) == "a 0,2  b 40,2  c 0,16  d 20,16  e 40,16  . 0,28");
    CHECK(shown::borders(page) ==
          "-1,0 62x2  -1,12 22x2  19,12 22x4  39,12 22x2  -1,26 62x2  "
          "-1,0 2x12  39,0 2x12  59,0 2x12  -1,12 2x14  19,12 2x14  39,12 2x14  59,12 2x14");
}

TEST_CASE("the parts of a table style give shading, borders and margins") {
    TablePartStyle header;
    header.part = TablePart::FirstRow;
    CellProps look = only(&CellProps::shading, filled(0x000080));
    look.borderTop = look.borderBottom = look.borderStart = look.borderEnd = thick(2);
    look.borderInsideV = Border(); // none between the columns
    header.cell = ref(look);
    Style style;
    style.id = "Grid";
    style.kind = StyleKind::Table;
    style.table = ref(only(&TableProps::borderInsideH, thick(1)));
    style.parts = {header};
    TableProps props = bare();
    props.style = "Grid";
    props.look = TableLook{.firstRow = true};
    Document document = pages(
        tableOf(props, {20, 20}, row(lettered(u'a'), lettered(u'b')), row(lettered(u'c'), lettered(u'd'))),
        p());
    StyleSheet sheet;
    sheet.styles = {ref(style)};
    document.styles = ref(sheet);
    const PageLayout page = *laidOut(document).pages.at(0);
    CHECK(page.cells.at(0).shading == filled(0x000080));
    CHECK(page.cells.at(2).shading == Shading());
    CHECK(shown::borders(page) == "-1,0 42x2  -1,12 42x2  -1,0 2x12  39,0 2x12");
}

TEST_CASE("merged cells on one page are one cell") {
    const Cell start = with(merged(VerticalMerge::Start), lettered(u'a', 2));
    const Cell rest = with(merged(VerticalMerge::Continue), cell(p()));
    PageLayout page = firstPage(tableOf(ruled(2), {20, 20}, row(start, lettered(u'b')),
                                        row(rest, lettered(u'c')), row(lettered(u'd'), lettered(u'e'))),
                                p());
    CHECK(shown::lines(page) == "a 0,2  a 0,12  b 20,2  c 20,14  d 0,26  e 20,26  . 0,38");
    CHECK(shown::cells(page) == "0,0 20x24  20,0 20x12  20,12 20x12  0,24 20x12  20,24 20x12");
    CHECK(shown::borders(page).starts_with("-1,0 42x2  19,12 22x2  -1,24 42x2  -1,36 42x2  "));
    // What the text needs more than the rows have goes to the last of them.
    page = firstPage(fixedTable({20, 20},
                                row(with(merged(VerticalMerge::Start), lettered(u'a', 4)), lettered(u'b')),
                                row(rest, lettered(u'c'))),
                     p());
    CHECK(shown::cells(page) == "0,0 20x40  20,0 20x10  20,10 20x30");
    // Aligned in all of the rows.
    CellProps bottom = merged(VerticalMerge::Start);
    bottom.verticalAlignment = VerticalAlignment::Bottom;
    page = firstPage(
        fixedTable({20, 20}, row(with(bottom, lettered(u'a')), lettered(u'b')), row(rest, lettered(u'c', 2))),
        p());
    CHECK(shown::lines(page) == "a 0,20  b 20,0  c 20,10  c 20,20  . 0,30");
    // All cells of a row merged with those above: it still has a height.
    page =
        firstPage(fixedTable({20}, row(with(merged(VerticalMerge::Start), lettered(u'a'))), row(rest)), p());
    CHECK(shown::cells(page) == "0,0 20x20");
}

TEST_CASE("a page that ends in merged cells shows all text once") {
    const Cell start = with(merged(VerticalMerge::Start), lettered(u'a', 3));
    const Cell rest = with(merged(VerticalMerge::Continue), cell(p()));
    const LayoutState state = on(fixedTable({20, 20}, row(start, lettered(u'b')), row(rest, lettered(u'c')),
                                            row(rest, lettered(u'd', 4))),
                                 p(u"z"));
    // The text goes down beside the rows, and the cell goes on, empty.
    CHECK(linesOn(state) ==
          Pages{"a 0,0  a 0,10  a 0,20  b 20,0  c 20,10  d 20,20  d 20,30  d 20,40", "d 20,0  z 0,10"});
    CHECK(shown::cells(*state.pages.at(0)) == "0,0 20x50  20,0 20x10  20,10 20x10  20,20 20x30");
}

TEST_CASE("paragraphs in a cell: space, borders, hidden ones, and an opaque block") {
    ParagraphProps spaced;
    spaced.spaceBefore = pt(4);
    spaced.spaceAfter = pt(6);
    PageLayout page =
        firstPage(fixedTable({40}, row(cell(with(spaced, p(u"a")), with(spaced, p(u"b"))))), p(u"z"));
    CHECK(shown::lines(page) == "a 0,4  b 0,24  z 0,40"); // also above the first and below the last one
    page = firstPage(fixedTable({40}, row(cell(with(boxed(), p(u"a")), with(boxed(), p(u"b"))))), p(u"z"));
    CHECK(shown::lines(page) == "a 0,5  b 0,15  z 0,30");
    CHECK(page.items.at(0).fragment->box.has_value());
    CHECK(page.items.at(1).fragment->box.value_or(ParagraphBox()).goesOn);
    page = firstPage(fixedTable({40}, row(cell(hidden(p(u"a")), p(u"b"), hidden(p(u"c"))))), p(u"z"));
    CHECK(shown::lines(page) == "b 0,0  z 0,10");
    page = firstPage(fixedTable({40}, row(cell(hidden(p(u"a")), hidden(p(u"b"))))), p(u"z"));
    CHECK(shown::lines(page) == ". 0,0  z 0,10"); // the caret needs a line
    page = firstPage(fixedTable({40}, row(cell(opaque(), hidden(p())))), p(u"z"));
    CHECK(shown::lines(page) == ". 0,0  . 0,30  z 0,40");
    CHECK(page.items.at(0).fragment->lines.at(0).line->parts.at(0).width == pt(40));
}

TEST_CASE("a table in a cell") {
    const Table inner =
        fixedTable({15, 15}, row(lettered(u'b'), lettered(u'c')), row(lettered(u'd'), lettered(u'e')));
    TableProps props = bare();
    props.marginStart = pt(5);
    const PageLayout page =
        firstPage(tableOf(props, {60, 20}, row(cell(p(u"a"), inner, p(u"f")), lettered(u'g'))), p(u"z"));
    CHECK(shown::lines(page) == "a 5,0  b 5,10  c 20,10  d 5,20  e 20,20  f 5,30  g 65,0  z 0,40");
    CHECK(shown::cells(page) == "0,0 60x40  5,10 15x10  20,10 15x10  5,20 15x10  20,20 15x10  60,0 20x40");
    CHECK(page.cells.at(1).around == 0);
    CHECK(page.cells.at(5).around == noCell);
    CHECK(page.items.at(1).cell == 1);
}

TEST_CASE("space and borders of the paragraphs around a table") {
    ParagraphProps upper = only(&ParagraphProps::spaceAfter, pt(3)),
                   lower = only(&ParagraphProps::spaceBefore, pt(4));
    CHECK(shown::lines(firstPage(with(upper, p(u"a")), tableOf(ruled(2), {20}, row(lettered(u'b'))),
                                 with(lower, p(u"c")))) == "a 0,0  b 0,15  c 0,31");
}

// ---- Over pages ----

TEST_CASE("rows go on on the next page, and a row is split where its cells are full") {
    CHECK(linesOn(on(fixedTable({20, 20}, row(lettered(u'a', 3), lettered(u'b')),
                                row(lettered(u'c', 2), lettered(u'd')), row(lettered(u'e'), lettered(u'f'))),
                     p(u"z"))) ==
          Pages{"a 0,0  a 0,10  a 0,20  b 20,0  c 0,30  c 0,40  d 20,30", "e 0,0  f 20,0  z 0,10"});
    const LayoutState state =
        on(p(u"x"), fixedTable({20, 20}, row(lettered(u'a', 6), lettered(u'b', 2))), p(u"z"));
    CHECK(linesOn(state) ==
          Pages{"x 0,0  a 0,10  a 0,20  a 0,30  a 0,40  b 20,10  b 20,20", "a 0,0  a 0,10  z 0,20"});
    CHECK(shown::cells(*state.pages.at(0)) == "0,10 20x40  20,10 20x40");
    CHECK(shown::cells(*state.pages.at(1)) == "0,0 20x20  20,0 20x20"); // the finished cell goes on, empty
}

TEST_CASE("rows that are not split, and rows that never fit") {
    const Row whole = with(wholeRow(), row(lettered(u'a', 4)));
    CHECK(linesOn(on(p(u"x"), p(u"y"), fixedTable({20}, whole), p(u"z"))) ==
          Pages{"x 0,0  y 0,10", "a 0,0  a 0,10  a 0,20  a 0,30  z 0,40"});
    // Higher than a page: on a new page it is split after all.
    CHECK(linesOn(on(p(u"x"), fixedTable({20}, with(wholeRow(), row(lettered(u'a', 7)))), p(u"z"))) ==
          Pages{"x 0,0", "a 0,0  a 0,10  a 0,20  a 0,30  a 0,40", "a 0,0  a 0,10  z 0,20"});
    // One whose height is asked for, not its text: moved as a whole, and cut to the page.
    LayoutState state = on(p(u"x"), fixedTable({20}, with(rowHeight(45), row(lettered(u'a')))), p(u"z"));
    CHECK(linesOn(state) == Pages{"x 0,0", "a 0,0", "z 0,0"});
    state = on(p(u"x"), fixedTable({20}, with(rowHeight(400), row(lettered(u'a')))), p(u"z"));
    CHECK(linesOn(state) == Pages{"x 0,0", "a 0,0", "z 0,0"});
    CHECK(shown::cells(*state.pages.at(1)) == "0,0 20x50");
    // A line that is higher than a page.
    const Paragraph tall = p({r(u"a", only(&RunProps::size, pt(80)))});
    state = on(fixedTable({50, 20}, row(cell(tall, p(u"b")), lettered(u'c', 2))), p(u"z"));
    CHECK(linesOn(state) == Pages{"a 0,0  c 50,0  c 50,10", "b 0,0  z 0,10"});
}

TEST_CASE("the line below a header that repeats is that of the row there") {
    const auto topped = [](double width, char16_t letter) {
        return row(with(only(&CellProps::borderTop, thick(width)), lettered(letter)));
    };
    const Row header = with(headerRow(), row(lettered(u'h')));
    LayoutState state = on(fixedTable({20}, header, topped(4, u'a'), row(lettered(u'b')), row(lettered(u'c')),
                                      topped(2, u'd'), row(lettered(u'e'))));
    CHECK(linesOn(state) == Pages{"h 0,0  a 0,14  b 0,24  c 0,34", "h* 0,0  d 0,12  e 0,22"});
    CHECK(shown::borders(*state.pages.at(1)) == "0,10 20x2");
    state = on(fixedTable({20}, header, topped(4, u'a'), row(lettered(u'b')), row(lettered(u'c')),
                          row(lettered(u'd'))));
    CHECK(linesOn(state).at(1) == "h* 0,0  d 0,10");
    CHECK(shown::borders(*state.pages.at(1)).empty());
    // Also where a merged cell goes on below the header.
    state = on(tableOf(ruled(2), {20}, header, row(with(merged(VerticalMerge::Start), lettered(u'a', 4))),
                       row(with(merged(VerticalMerge::Continue), cell(p())))));
    CHECK(shown::borders(*state.pages.at(1)).starts_with("-1,0 22x2  -1,12 22x2  "));
}

TEST_CASE("space and margins higher than a page give way to the text") {
    Paragraph low = p(u"a");
    low.props = ref(only(&ParagraphProps::spaceBefore, pt(700)));
    CHECK(linesOn(on(fixedTable({20}, row(cell(low, p(u"b")))), p(u"z"))) ==
          Pages{"a 0,40", "b 0,0  z 0,10"});
    const Cell pushed = with(only(&CellProps::marginTop, pt(700)), cell(p(u"a"), p(u"b")));
    CHECK(linesOn(on(fixedTable({20}, row(pushed)))) == Pages{"a 0,40", "b 0,40"});
    const Cell nested =
        with(only(&CellProps::marginBottom, pt(700)), cell(fixedTable({20}, row(pushed)), p(u"c")));
    CHECK(linesOn(on(fixedTable({20}, row(nested)))) == Pages{"a 0,0", "b 0,0", "c 0,0"});
}

TEST_CASE("rows of a nested table that only go on with a merged cell fill pages like others") {
    Table inner = fixedTable({20}, row(with(merged(VerticalMerge::Start), lettered(u'a'))));
    for (int i = 0; i < 12; ++i)
        inner.rows.push_back(ref(row(with(merged(VerticalMerge::Continue), cell(p())))));
    const LayoutState state = on(fixedTable({20}, row(cell(inner, p(u"b")))), p(u"z"));
    CHECK(linesOn(state) == Pages{"a 0,0", "", "b 0,30  z 0,40"});
    REQUIRE(state.pages.at(1)->cells.size() == 2); // the one around, and one over five rows
    CHECK(state.pages.at(1)->cells.at(1).rows == 5);
}

TEST_CASE("header rows repeat on each page of the table") {
    const Row header = with(headerRow(), row(lettered(u'h')));
    LayoutState state = on(p(u"x"),
                           fixedTable({20}, header, row(lettered(u'a', 2)), row(lettered(u'b', 2)),
                                      row(lettered(u'c', 2)), row(lettered(u'd'))),
                           p(u"z"));
    CHECK(linesOn(state) ==
          Pages{"x 0,0  h 0,10  a 0,20  a 0,30  b 0,40", "h* 0,0  b 0,10  c 0,20  c 0,30  d 0,40", "z 0,0"});
    CHECK(state.pages.at(1)->cells.at(0).isRepeated);
    CHECK_FALSE(state.pages.at(1)->cells.at(1).isRepeated);

    // Two of them, no more than half of the page; three are too many.
    const auto headed = [&](std::size_t count) {
        Table table = fixedTable({20}, row(lettered(u'a', 2)), row(lettered(u'b')), row(lettered(u'c', 2)));
        table.rows.insert(table.rows.begin(), count, ref(header));
        return linesOn(on(table, p(u"z")));
    };
    CHECK(headed(2) ==
          Pages{"h 0,0  h 0,10  a 0,20  a 0,30  b 0,40", "h* 0,0  h* 0,10  c 0,20  c 0,30  z 0,40"});
    CHECK(headed(3) == Pages{"h 0,0  h 0,10  h 0,20  a 0,30  a 0,40", "b 0,0  c 0,10  c 0,20  z 0,30"});
    // Without another row there is nothing to repeat them for.
    Table only = fixedTable({20}, header, header, header, header, header, header);
    CHECK(linesOn(on(only, p(u"z"))) == Pages{"h 0,0  h 0,10  h 0,20  h 0,30  h 0,40", "h 0,0  z 0,10"});
}

TEST_CASE("a header gives way to a row that needs its room") {
    const Row header = with(headerRow(), row(lettered(u'h')));
    // Four lines fit below the header, five only without it.
    const auto rows = [&](int lines, const RowProps& props) {
        return linesOn(
            on(p(u"x"),
               fixedTable({20}, header, row(lettered(u'a', 3)), with(props, row(lettered(u'b', lines)))),
               p(u"z")));
    };
    CHECK(rows(4, wholeRow()) ==
          Pages{"x 0,0  h 0,10  a 0,20  a 0,30  a 0,40", "h* 0,0  b 0,10  b 0,20  b 0,30  b 0,40", "z 0,0"});
    CHECK(rows(5, wholeRow()) ==
          Pages{"x 0,0  h 0,10  a 0,20  a 0,30  a 0,40", "b 0,0  b 0,10  b 0,20  b 0,30  b 0,40", "z 0,0"});
    // Split over three pages: the header is back where the rest fits below it.
    for (const RowProps& props : {RowProps(), wholeRow()})
        CHECK(rows(7, props) == Pages{"x 0,0  h 0,10  a 0,20  a 0,30  a 0,40",
                                      "b 0,0  b 0,10  b 0,20  b 0,30  b 0,40",
                                      "h* 0,0  b 0,10  b 0,20  z 0,30"});
}

TEST_CASE("a heading goes with the first row of the table behind it") {
    const ParagraphProps next = only(&ParagraphProps::keepWithNext, true);
    CHECK(linesOn(on(rows(3), with(next, p(u"k")), fixedTable({20}, with(wholeRow(), row(lettered(u'a', 2)))),
                     p(u"z"))) == Pages{"x 0,0  x 0,10  x 0,20", "k 0,0  a 0,10  a 0,20  z 0,30"});
}

TEST_CASE("borders and the ends of pages") {
    const LayoutState state = on(tableOf(ruled(2), {20}, row(lettered(u'a')), row(lettered(u'b')),
                                         row(lettered(u'c')), row(lettered(u'd'))),
                                 p());
    // Three rows of 12 and the line below take 38; a fourth needs 50 in all.
    CHECK(linesOn(state) == Pages{"a 0,2  b 0,14  c 0,26  d 0,38", ". 0,0"});
    const LayoutState more = on(p(u"x"),
                                tableOf(ruled(2), {20}, row(lettered(u'a')), row(lettered(u'b')),
                                        row(lettered(u'c')), row(lettered(u'd'))),
                                p());
    CHECK(linesOn(more) == Pages{"x 0,0  a 0,12  b 0,24  c 0,36", "d 0,2  . 0,14"});
    CHECK(shown::borders(*more.pages.at(0)).starts_with("-1,10 22x2  -1,22 22x2  -1,34 22x2  -1,46 22x2  "));
    CHECK(shown::borders(*more.pages.at(1)).starts_with("-1,0 22x2  -1,12 22x2  ")); // closed on both pages
    // Four rows of 50 in all would fill the page, but not with the line below them.
    CHECK(linesOn(on(tableOf(ruled(2), {20}, with(rowHeight(14), row(lettered(u'a'))), row(lettered(u'b')),
                             row(lettered(u'c')), row(lettered(u'd'))),
                     p())) == Pages{"a 0,2  b 0,16  c 0,28", "d 0,2  . 0,14"});
}

TEST_CASE("a table in a cell goes over pages with the row around it") {
    const Table inner = fixedTable({20}, with(headerRow(), row(lettered(u'h'))), row(lettered(u'b', 3)),
                                   with(wholeRow(), row(lettered(u'c', 3))));
    const LayoutState state =
        on(fixedTable({50, 30}, row(cell(p(u"a"), inner, p(u"d")), lettered(u'e', 6))), p(u"z"));
    CHECK(linesOn(state) ==
          Pages{"a 0,0  h 0,10  b 0,20  b 0,30  b 0,40  e 50,0  e 50,10  e 50,20  e 50,30  e 50,40",
                "c 0,0  c 0,10  c 0,20  d 0,30  e 50,0  z 0,40"});
    CHECK(state.pages.at(1)->start.linesBefore == 10);
}

TEST_CASE("tables nested as deep as commands let them") {
    Block inside = block(rows(12));
    Table table;
    for (int depth = 0; depth < 32; ++depth) {
        Cell around;
        around.children = BlockList(std::vector<Block>{inside, block(p())});
        table = tableOf(ruled(1), {90}, row(around), row(cell(p(u"q"))));
        inside = block(table);
    }
    const LayoutState state = on(table, p(u"z"));
    std::size_t lines = 0;
    for (const Ref<PageLayout>& page : state.pages) {
        CHECK_FALSE(page->items.empty());
        for (const PlacedFragment& item : page->items)
            lines += item.fragment->lines.size();
    }
    CHECK(lines == 12 + 2 * 32 + 1);
}

TEST_CASE("numbered notes in a table, and in a header that repeats") {
    const auto noted = [] { return p({obj(NoteRef{{2}, false})}); };
    const Document document =
        pages(noted(),
              fixedTable({40}, with(headerRow(), row(cell(noted()))), row(cell(rows(3))), row(cell(noted()))),
              noted(), story(StoryKind::Footnote, p(u"note")));
    const LayoutState state = laidOut(document);
    std::u16string marks;
    for (const Ref<PageLayout>& page : state.pages)
        for (const PlacedFragment& item : page->items)
            if (item.region == RegionKind::Body)
                for (const LinePart& part : item.fragment->lines.at(0).line->parts)
                    marks += part.shown;
    CHECK(marks == u"12234");
}

TEST_CASE("page breaks inside of a table end only a line") {
    CHECK(linesOn(on(fixedTable({40}, row(cell(p({r(u"a"), obj(Break{}), r(u"b")}),
                                               with(only(&ParagraphProps::pageBreakBefore, true), p(u"c"))))),
                     p(u"z"))) == Pages{"a 0,0  b 0,10  c 0,20  z 0,30"});
}

TEST_CASE("a table that does not fit in an exact height is cut with its borders") {
    const Table inner = tableOf(ruled(2), {30}, row(lettered(u'a')), row(lettered(u'b')));
    const PageLayout page =
        firstPage(fixedTable({40}, with(rowHeight(15, HeightRule::Exactly), row(cell(inner, p())))), p(u"z"));
    CHECK(shown::cells(page) == "0,0 40x15  0,0 30x12  0,12 30x3");
    CHECK(page.cells.at(2).isClipped);
    CHECK(shown::borders(page) == "0,0 31x2  0,12 31x2  0,0 1x12  29,0 2x12  0,12 1x3  29,12 2x3");
}
