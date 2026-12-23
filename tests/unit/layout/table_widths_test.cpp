#include "layout/table_widths.h"

#include "support/tables.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// Where the columns begin and the last one ends, in points from the edge of the body, which is 100 wide,
// rounded to a hundredth.
std::vector<double> columnsOf(const Table& table) {
    const LayoutState state = laidOut(pages(table, p()));
    std::vector<double> result;
    for (const Emu each : *state.columns.at(0))
        result.push_back(std::round(toPoints(each) * 100) / 100);
    return result;
}
using Columns = std::vector<double>;

TableProps fitted() {
    TableProps props = bare();
    props.fixedLayout = false;
    return props;
}
CellProps wide(double points) { return only(&CellProps::width, TableWidth{WidthKind::Length, pt(points)}); }
Cell words(const std::u16string& text) { return cell(p(text)); }

} // namespace

// A letter is 5 points wide.
TEST_CASE("columns fit their widest line, up to the width of the page") {
    CHECK(columnsOf(tableOf(fitted(), {72, 72}, row(words(u"abcd"), words(u"ab")),
                            row(words(u"a"), words(u"abc")))) == Columns{0, 20, 35});
    // 60 and 100 are asked for, but only 100 is there. The words need 10 and 20.
    CHECK(
        columnsOf(tableOf(fitted(), {72, 72}, row(words(u"ab ab ab ab "), words(u"abcd abcd abcd abcd ")))) ==
        Columns{0, 10 + 70 * 45. / 120, 100});
    // Words that do not fit are broken.
    CHECK(columnsOf(tableOf(fitted(), {72, 72},
                            row(words(std::u16string(30, u'a')), words(std::u16string(10, u'a'))))) ==
          Columns{0, 75, 100});
    // Empty columns can still be clicked.
    CHECK(columnsOf(tableOf(fitted(), {72, 72}, row(words(u""), words(u"")))) == Columns{0, 5, 10});
}

TEST_CASE("the widths that cells and tables ask for") {
    const auto two = [](TableProps props, double first, double second) {
        return columnsOf(tableOf(std::move(props), {72, 72},
                                 row(with(wide(first), words(u"abcd")), with(wide(second), words(u"ab")))));
    };
    CHECK(two(fitted(), 30, 40) == Columns{0, 30, 70});
    CHECK(two(fitted(), 10, 40) == Columns{0, 20, 60}); // not narrower than the word
    CHECK(two(fitted(), 150, 50) == Columns{0, 73.53, 100});
    TableProps props = fitted();
    props.width = TableWidth{WidthKind::Length, pt(80)};
    CHECK(two(props, 30, 10) == Columns{0, 60, 80}); // grown in proportion
    props.width = TableWidth{WidthKind::Percent, 2500};
    CHECK(two(props, 30, 40) == Columns{0, 20 + 20 * 10. / 40, 50});
    const CellProps quarter = only(&CellProps::width, TableWidth{WidthKind::Percent, 1250});
    CHECK(columnsOf(tableOf(fitted(), {72, 72}, row(with(quarter, words(u"a")), words(u"ab")))) ==
          Columns{0, 25, 35});
    CellProps unbroken = only(&CellProps::noWrap, true);
    CHECK(columnsOf(tableOf(fitted(), {72, 72},
                            row(with(unbroken, words(u"ab ab ab ab")), words(std::u16string(20, u'x'))))) ==
          Columns{0, 35.48, 100});
}

TEST_CASE("cells over several columns, margins, indents, labels and tables in cells count") {
    const CellProps two = only(&CellProps::gridSpan, 2U);
    CHECK(columnsOf(tableOf(fitted(), {30, 10}, row(words(u"a"), words(u"a")),
                            row(with(two, words(u"abcdefghij"))))) ==
          Columns{0, 35, 50}); // 40 are missing, shared by the grid
    TableProps props = fitted();
    props.marginStart = pt(3);
    props.marginEnd = pt(4);
    ParagraphProps moved = only(&ParagraphProps::indentStart, pt(6));
    moved.indentEnd = pt(2);
    CHECK(columnsOf(tableOf(props, {72}, row(cell(with(moved, p(u"abc")))))) == Columns{0, 30});
    CHECK(columnsOf(tableOf(fitted(), {72, 72},
                            row(cell(tableOf(fitted(), {9, 9}, row(words(u"ab"), words(u"abc"))), p()),
                                words(u"a")))) == Columns{0, 25, 30});
}

TEST_CASE("fixed columns, and grids of damaged files") {
    const auto grid = [](std::vector<Emu> widths) {
        Table table = fixedTable({}, row(words(u"abcdef"), words(u"b")));
        table.grid = std::move(widths);
        return columnsOf(table);
    };
    CHECK(grid({pt(10), pt(200)}) == Columns{0, 10, 210}); // also over the edge of the page
    CHECK(grid({0, 0}) == Columns{0, 50, 100});
    CHECK(grid({-pt(5), pt(20)}) == Columns{0, 0, 20});
    CHECK(grid({}) == Columns{0, 100});
    CHECK(grid({INT64_MAX, INT64_MAX}) == Columns{0, 1584, 3168});
}

TEST_CASE("a table of very many cells has the columns of its grid") {
    std::vector<Ref<Row>> rows(TableFlow::mostFittedCells / 2, ref(row(words(u"a"), words(u"a"))));
    Table table = tableOf(fitted(), {30, 40});
    table.rows = rows;
    CHECK(columnsOf(table) == Columns{0, 5, 10});
    table.rows.push_back(rows.front());
    CHECK(columnsOf(table) == Columns{0, 30, 70});
}
