#include "core/commands/tables.h"

#include "core/base/document_limits.h"
#include "core/commands/text.h"
#include "support/commands.h"
#include "support/slices.h"
#include "support/table_notation.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <limits>
#include <numeric>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

// Rows and columns of tables with merged cells, as text (support/table_notation.h).

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::table_commands {

namespace {

Transaction above(const EditContext& context) { return insertRows(context, RowSide::Above); }
Transaction below(const EditContext& context) { return insertRows(context, RowSide::Below); }
Transaction left(const EditContext& context) { return insertColumns(context, ColumnSide::Left).value(); }
Transaction right(const EditContext& context) { return insertColumns(context, ColumnSide::Right).value(); }

// Runs the command on a document that it changes, in few steps, and undoes and redoes it. Returns what it
// gives.
tables::Case run(const Document& document, const Selection& selection, const Command& command) {
    const std::vector<Violation> before = validate(document);
    REQUIRE(before.empty());
    Editor editor(document);
    REQUIRE(editor.setSelection(selection).ok());
    const Transaction transaction = command(editor.context());
    CHECK(transaction.steps.size() <= 2);
    CHECK_FALSE(transaction.steps.empty());
    CHECK(obeysRule1(document, transaction.steps));
    const Result<void> done = editor.run(transaction);
    INFO((done ? std::string() : done.error().message));
    REQUIRE(done.ok());
    CHECK(validate(editor.document()).empty());
    CHECK(editor.document() != document);
    tables::Case result{editor.document(), editor.selection()};
    REQUIRE(editor.undo());
    CHECK(editor.document() == document);
    CHECK(editor.selection() == selection);
    REQUIRE(editor.redo());
    CHECK(editor.document() == result.document);
    CHECK(editor.selection() == result.selection);
    return result;
}
tables::Case run(const tables::Case& start, const Command& command) {
    return run(start.document, start.selection, command);
}

void checkTable(std::u16string_view before, const Command& command, const std::string& after) {
    const tables::Case start = tables::parse(before);
    INFO("before: " << tables::print(start.document, start.selection));
    const tables::Case result = run(start, command);
    CHECK(tables::print(result.document, result.selection) == after);
}

using tables::changeRow;
using tables::withTable;

// "first row to end, first column to end"
std::string areaOf(std::u16string_view text) {
    const tables::Case start = tables::parse(text);
    const std::optional<TableArea> area = touchedArea(start.document, start.selection);
    if (!area)
        return "none";
    CHECK(area->table->id == BlockId{2});
    return std::to_string(area->firstRow) + "-" + std::to_string(area->endRow) + ", " +
           std::to_string(area->firstColumn) + "-" + std::to_string(area->endColumn);
}

template <class Change>
void changeCell(Table& table, std::size_t row, std::size_t index, const Change& change) {
    changeRow(table, row, [&](Row& line) {
        Cell cell = *line.cells.at(index);
        CellProps props = *cell.props;
        change(cell, props);
        cell.props = ref(std::move(props));
        line.cells.at(index) = ref(std::move(cell));
    });
}

OpaqueXml xmlOf(std::string xml) { return {std::move(xml), {}, {}, {}, {}}; }

} // namespace

// --- What a selection touches

TEST_CASE("a selection touches all rows and columns of the cells at its ends, and those between") {
    CHECK(areaOf(u"a @b / c d") == "0-1, 1-2");
    CHECK(areaOf(u"[a b / c ]d / e f") == "0-2, 0-2");
    CHECK(areaOf(u"a [b / ]c d") == "0-2, 0-2"); // a rectangle, also from right to left
    CHECK(areaOf(u"]a b / c [d") == "0-2, 0-2");
    CHECK(areaOf(u"a @b-- / c d e f") == "0-1, 1-4");
    CHECK(areaOf(u". . @a / b c d") == "0-1, 2-3");
    CHECK(areaOf(u"a b / @_c d / ^e f / ^g h / i j") == "1-4, 0-1");
    CHECK(areaOf(u"a b / _c d / ^e f / @^g h / i j") == "1-4, 0-1"); // from inside the hidden part
    CHECK(areaOf(u"@a b / ^c d / e f") == "0-2, 0-1");               // a start needs no mark
    CHECK(areaOf(u"@_a b / _c d / ^e f") == "0-1, 0-1");             // two merges
    CHECK(areaOf(u"@_a- b / ^c- d") == "0-2, 0-2");
    // Cells between that reach further change nothing, or a wall of bricks would be touched as a whole.
    CHECK(areaOf(u"[a- b- / ]c d- e") == "0-2, 0-2");
    CHECK(areaOf(u"_a b / ^c [d / ]e f") == "1-3, 0-2");
}

TEST_CASE("the selection over an area touches that area, from cells that show") {
    const auto over = [](std::u16string_view text, std::size_t firstRow, std::size_t endRow,
                         std::size_t firstColumn, std::size_t endColumn) {
        tables::Case start = tables::parse(text);
        const Ref<Table>& table = std::get<Ref<Table>>(body(start.document).at(1));
        const std::optional<Selection> made =
            selectionOver({table, firstRow, endRow, firstColumn, endColumn});
        return made ? tables::print(start.document, *made) : "none";
    };
    CHECK(over(u"a b c / d e f", 1, 2, 0, 3) == "a b c / [d e ]f");
    CHECK(over(u"a b c / d e f", 0, 2, 1, 2) == "a [b c / d ]e f");
    CHECK(over(u"a- b / c d- / e f g", 0, 3, 1, 2) == "[a- b / c d- / e ]f g");
    CHECK(over(u"a _b / c ^d", 1, 2, 0, 2) == "a ]_b / [c ^d");     // the end of the merged cell
    CHECK(over(u". a b / c d .", 0, 2, 0, 1) == ". a b / []c d ."); // the only cell there
    CHECK(over(u". a b / c d .", 0, 1, 0, 1) == "none");
}

TEST_CASE("without a table around both ends nothing is touched, and nothing is done") {
    for (const std::u16string_view text :
         {u"{a^} T({b}) {}", u"{a[} T({b]}) {}", u"T({a[}) T({b]}) {}", u"{[a} T({b}) {c]}"}) {
        const Marked start = parse(text);
        CHECK_FALSE(touchedArea(start.document, start.selection));
        for (const Command& command : {Command(above), Command(below), Command(left), Command(right),
                                       Command(deleteRows), Command(deleteColumns)})
            check(text, command, text);
    }
    CHECK_FALSE(touchedArea(parse(u"{}").document, {{{77}, 0}, {{77}, 0}}));
}

TEST_CASE("the innermost table around both ends counts") {
    check(u"T({a} T({b^}) {c}) {}", below, u"T({a} T({b} / {^}) {c}) {}");
    check(u"T({a} T({b[}) {c]}) {}", below, u"T({a} T({b}) {c} / {^}) {}");
    check(u"T(T({a[}) {}|T({b]}) {}) {}", deleteColumns, u"{^}");
    check(u"W(T(F({a^}) {}|{b})  {})", deleteColumns, u"W(T({^b}) {})");
}

TEST_CASE("a deletion that starts outside a table only clears cells") {
    const auto erase = [](const EditContext& context) {
        return deleteSelection(context, DeleteUnit::GraphemeAfter);
    };
    check(u"{a[b} T({c}|{d]e} / {f}|{g}) {}", erase, u"{a^} T({}|{e} / {f}|{g}) {}");
    check(u"T({a}|{b[c} / {d}|{e}) {f]g}", erase, u"T({a}|{b^} / {}|{}) {g}");
}

// --- Rows

TEST_CASE("as many rows are inserted as are touched, with the cells of the row beside them") {
    checkTable(u"a @b / c d", above, "* @* / a b / c d");
    checkTable(u"a @b / c d", below, "a b / * @* / c d");
    checkTable(u"a b / c @d", below, "a b / c d / * @*");
    checkTable(u"[a b / c ]d / e f", above, "@* * / * * / a b / c d / e f");
    checkTable(u"[a b / c ]d / e f", below, "a b / c d / @* * / * * / e f");
    checkTable(u". a-- @b . / c d---- ", below, ". a-- b . / . *-- @* . / c d----");
    checkTable(u". a-- b . / c @d---- ", above, ". a-- b . / * @*---- / c d----");
    checkTable(u"() / @a", above, "() / @* / a");
}

TEST_CASE("one row or column is inserted beside the cell that holds both ends, also if it is merged") {
    checkTable(u"@_a b / ^c d / e f", above, "@* * / _a b / ^c d / e f");
    checkTable(u"@_a b / ^c d / e f", below, "_a b / ^c d / @* * / e f");
    checkTable(u"_a b / @^c d / e f", above, "@* * / _a b / ^c d / e f");  // also from a hidden part
    checkTable(u"[_a b / ]^c d / e f", below, "_a b / ^c d / @* * / e f"); // the same cell to a reader
    checkTable(u"a @b- c / d e f g", left, "a @* b- c / d * e f g");
    checkTable(u"a @b- c / d e f g", right, "a b- @* c / d e f * g");
    checkTable(u"@_a- b / ^c- d", right, "_a- @* b / ^c- * d");
    check(u"T({[a} {b]}|{c}) {}", right, u"T({a} {b}|{^}|{c}) {}");
    check(u"T({[a} T({b]}) {c}|{d}) {}", left, u"T({^}|{a} T({b}) {c}|{d}) {}");
    // Two merges are two cells, and a deletion takes all that the one cell covers.
    checkTable(u"[_a b / ^c ]d", above, "@* * / * * / _a b / ^c d");
    checkTable(u"@_a b / ^c d / e f", deleteRows, "@e f");
    checkTable(u"a @b- c / d e f g", deleteColumns, "a @c / d g");

    const auto newOnes = [](std::u16string_view text) {
        const tables::Case start = tables::parse(text);
        const TableArea area = touchedArea(start.document, start.selection).value_or(TableArea());
        return std::pair(area.newRows(), area.newColumns());
    };
    CHECK(newOnes(u"@_a- b / ^c- d") == std::pair(std::size_t{1}, std::size_t{1}));
    CHECK(newOnes(u"[_a- b / ^c- ]d") == std::pair(std::size_t{2}, std::size_t{3}));
}

TEST_CASE("a row inserted above a header row is one too, and any other new row is not") {
    // Which rows are header rows, with the first `count` rows being so before.
    const auto headers = [](std::u16string_view text, std::size_t count, const Command& command) {
        const tables::Case start = withTable(tables::parse(text), [count](Table& table) {
            for (std::size_t i = 0; i < count; ++i)
                changeRow(table, i, [](Row& row) { row.props = ref(only(&RowProps::repeatAsHeader, true)); });
        });
        std::string result;
        const Table changed = tables::tableOf(run(start, command).document);
        for (const Ref<Row>& row : changed.rows)
            result += row->props->repeatAsHeader == true ? 'H' : '-';
        return result;
    };
    CHECK(headers(u"@a / b", 1, above) == "HH-");
    CHECK(headers(u"@a / b", 1, below) == "H--");
    CHECK(headers(u"a / @b", 1, above) == "H--");
    CHECK(headers(u"@a / b / c", 2, below) == "HHH-");
    CHECK(headers(u"a / @b / c", 2, above) == "HHH-");
    CHECK(headers(u"a / @b / c", 2, below) == "HH--");
    CHECK(headers(u"[a / ]b / c", 1, above) == "HHH--");
    CHECK(headers(u"@a / b", 0, above) == "---");
    CHECK(headers(u"@a", 1, below) == "H-");
}

TEST_CASE("a row inserted inside a merge continues it, and beside it does not") {
    checkTable(u"_a @b / ^c d", below, "_a b / ^* @* / ^c d");
    checkTable(u"_a b / ^c @d", above, "_a b / ^* @* / ^c d");
    checkTable(u"a b / ^c @d", above, "a b / ^* @* / ^c d");
    checkTable(u"_a b / ^c @d", below, "_a b / ^c d / * @*");
    checkTable(u"_a @b / ^c d", above, "* @* / _a b / ^c d");
    checkTable(u"_a @b / _c d / ^e f", below, "_a b / * @* / _c d / ^e f");
    checkTable(u". _a- @b / . ^c- d", below, ". _a- b / . ^*- @* / . ^c- d");
    checkTable(u"_a [b / ^c ]d / ^e f", below, "_a b / ^c d / ^* @* / ^* * / ^e f");
}

TEST_CASE("the caret does not go into a hidden cell") {
    checkTable(u"_a b / ^c [d / ]e f", above, "@_a b / ^* * / ^* * / ^c d / e f");
    checkTable(u"a b / _c- / ^d- / @e f", deleteRows, "a b / @_c- / ^d-");
}

TEST_CASE("the caret stays in the table when a cell starts with another one") {
    check(u"T(T({x}|{y}) {k}|{a^}) {}", deleteColumns, u"T(T({x}|{y}) {^k}) {}");
    check(u"T(T({x}) W({k})|{a^}) {}", deleteColumns, u"T(T({x}) W({^k})) {}");
    check(u"T(F({k} T({x}) {})|{a^}) {}", deleteColumns, u"T(F({^k} T({x}) {})) {}");
    check(u"T(W(T({x}) {k})|{a^}) {}", deleteColumns, u"T(W(T({x}) {^k})) {}");
    check(u"T(T({x}|{y}) {k} / {a^}) {}", deleteRows, u"T(T({x}|{y}) {^k}) {}");
    const auto thrice = [](std::u16string_view text) {
        const Marked start = parse(text);
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        for (int i = 0; i < 3; ++i)
            REQUIRE(editor.run(deleteColumns(editor.context())).ok());
        return print(editor.document(), editor.selection());
    };
    CHECK(thrice(u"T(T({x}|{y}) {k}|{a^}|{b}) {}") == "{^}");
}

TEST_CASE("deleting rows gives a merge that started there to its next cell, with its text") {
    checkTable(u"@a b / c d", deleteRows, "@c d");
    checkTable(u"a b / c @d", deleteRows, "a @b");
    checkTable(u"a b / c @d / e f", deleteRows, "a b / e @f");
    checkTable(u"_a @b / ^c d / ^e f", deleteRows, "_a @d / ^e f");
    checkTable(u"_a b / ^c @d / ^e f", deleteRows, "_a b / ^e @f");
    checkTable(u"a @b / ^c d / ^e f", deleteRows, "_a @d / ^e f");
    checkTable(u"_a [b / ^c ]d / ^e f", deleteRows, "_a @f");
    checkTable(u"@_a b / ^c d / e f", deleteRows, "@e f");
    checkTable(u"a b / _c @d / ^e f", deleteRows, "a b / _c @f");
    checkTable(u"_a @b- / ^c d e", deleteRows, "_a @d e");
}

TEST_CASE("after deleting rows the caret is in the nearest cell") {
    checkTable(u"a b @c / d-", deleteRows, "@d-");
    checkTable(u"@a b / . c", deleteRows, ". @c");
    checkTable(u"@a / () / b", deleteRows, "() / @b");
    checkTable(u"a / b / () / @c / ()", deleteRows, "a / @b / () / ()");
}

TEST_CASE("without cells the table goes, and the caret to the paragraph behind it") {
    checkTable(u"@a", deleteRows, "before / @after");
    checkTable(u"[a b / c ]d", deleteRows, "before / @after");
    checkTable(u"@_a b / ^c d", deleteRows, "before / @after");
    checkTable(u"@a b / ()", deleteRows, "before / @after");
    checkTable(u"@a", deleteColumns, "before / @after");
    checkTable(u"[a ]b / c d", deleteColumns, "before / @after");
    checkTable(u". @a / . . / ()", deleteColumns, "before / @after");
    check(u"{a} T({b^}) T({c}) {}", deleteRows, u"{a} T({^c}) {}");
    check(u"T({b^}) O {}", deleteRows, u"O {^}");
    check(u"F({a} T({b^}) {c}) {}", deleteRows, u"F({a} {^c}) {}");
    check(u"W(T({b^}) {})", deleteRows, u"W({^})");
    check(u"T(T({b^}) W({})) {}", deleteColumns, u"T(W({^})) {}");
}

// --- Columns

TEST_CASE("as many columns are inserted as are touched") {
    checkTable(u"a @b / c d", left, "a @* b / c * d");
    checkTable(u"a @b / c d", right, "a b @* / c d *");
    checkTable(u"@a b / c d", left, "@* a b / * c d");
    checkTable(u"[a b / c ]d", right, "a b @* * / c d * *");
}

TEST_CASE("a cell that reaches across a new column gets wider") {
    checkTable(u"a @b / c-", left, "a @* b / c--");
    checkTable(u"@a b / c-", right, "a @* b / c--");
    checkTable(u"@a b / c-", left, "@* a b / * c-");
    checkTable(u"a @b / c-", right, "a b @* / c- *");
    checkTable(u"_a- / ^b- / c @d", left, "_a-- / ^b-- / c @* d");
    checkTable(u"_a @b / ^c d", left, "_a @* b / ^c * d"); // beside a merge the new cells are not merged
    checkTable(u"@_a b / ^c d", right, "_a @* b / ^c * d");
    checkTable(u"x- [y / b ]c d", left, "@x--- y / b * * c d");
}

TEST_CASE("columns that a row leaves empty become more, and a shorter row stays as it is") {
    checkTable(u". @a / b c", left, ". @* a / b * c");
    checkTable(u". a / @b c", right, ". . a / b @* c");
    checkTable(u". a / @b c", left, ". . a / @* b c");
    checkTable(u"a . / b @c", left, "a . . / b @* c");
    checkTable(u"a . / b @c", right, "a . . / b c @*");
    checkTable(u"a . / @b c", right, "a * . / b @* c");
    checkTable(u"a / b @c", left, "a / b @* c");
    checkTable(u"a / b @c", right, "a / b c @*");
    checkTable(u"a / @b c", right, "a * / b @* c");
    checkTable(u"a @b / ()", left, "a @* b / ()");
    checkTable(u"a @b / . .", left, "a @* b / . . .");
}

TEST_CASE("deleting columns narrows cells, and removes those without any column left") {
    checkTable(u"a @b c / d e f", deleteColumns, "a @c / d f");
    checkTable(u"a @b / c d", deleteColumns, "@a / c");
    checkTable(u"a b / c @d e", deleteColumns, "a / c @e");
    checkTable(u"a @b c / d- e", deleteColumns, "a @c / d e");
    checkTable(u"a @b- c / d e f g", deleteColumns, "a @c / d g");
    checkTable(u"a @b- / c- d", deleteColumns, "@a / c");
    checkTable(u"a [b c / d- ]e", deleteColumns, "@a / d");
    checkTable(u"_a- @b / ^c- d", deleteColumns, "@_a- / ^c-");
    checkTable(u"_a- b / ^c- d / @e f g", deleteColumns, "_a b / ^c d / @f g");
    checkTable(u"@_a b / ^c d", deleteColumns, "@b / d");
}

TEST_CASE("deleting columns takes empty ones along, and rows with their last cell") {
    checkTable(u". a @b / c d e", deleteColumns, ". @a / c d");
    checkTable(u". a b / @c d e", deleteColumns, "a b / @d e");
    checkTable(u"a . / b @c", deleteColumns, "a / @b");
    checkTable(u". @a / b c", deleteColumns, "@b");
    checkTable(u"a- @b / c- / . . d", deleteColumns, "@a- / c-");
    checkTable(u"a @b / . . / ()", deleteColumns, "@a / . / ()");
    checkTable(u"a b / . . @c / d", deleteColumns, "a b / @d");
    checkTable(u"a / b / @c d / e f", deleteColumns, "@d / f"); // the caret stays in its row
    checkTable(u"a / b / c / d- @e", deleteColumns, "a / b / c / @d-");
}

// --- What new cells look like

TEST_CASE("new rows and cells look like those beside them, without content, tracking and identity") {
    const Ref<RevisionInfo> ann = ref(RevisionInfo{u"Ann", "2026"});
    const Ref<RevisionMarks> inserted = ref(RevisionMarks{ChangeMark{ann, {}}, {}, {}});
    OpaqueXml linked = xmlOf("<w:shape/>");
    linked.relationships.push_back({"r:id", "rId1", "image", "a.png", false});
    const OpaqueXml plain = xmlOf("<w:textDirection w:val=\"btLr\"/>");
    UnknownProps unknown;
    unknown.elements = {plain, linked, xmlOf("<w:cellMerge w:id=\"7\" w:vMerge=\"rest\"/>"),
                        xmlOf("<w:divId w:val=\"12\"/>"), xmlOf("<w:x w14:paraId='1'/>")};
    unknown.attributes = {{"", "w:rsidR", "00AA", {}},
                          {"", "w14:paraId", "1", {}},
                          {"", "w:author", "Ann", {}},
                          {"w:shd", "w:themeFill", "accent1", {}}};
    const UnknownProps kept{{plain}, {unknown.attributes[3]}};

    const tables::Case start = withTable(tables::parse(u"a @b / c d"), [&](Table& table) {
        changeRow(table, 0, [&](Row& row) {
            RowProps props;
            props.height = fromPoints(30);
            props.cantSplit = true;
            props.repeatAsHeader = true;
            props.unknown = unknown;
            row.props = ref(props);
            row.marks = inserted;
            row.propsChange = ref(PropsChange<RowProps>{ann, ref(RowProps{})});
        });
        changeCell(table, 0, 1, [&](Cell& cell, CellProps& props) {
            props.shading = Shading{ShadingPattern::Clear, 0, {}, {false, 0xFF0000}};
            props.verticalAlignment = VerticalAlignment::Center;
            props.unknown = unknown;
            cell.marks = inserted;
            cell.propsChange = ref(PropsChange<CellProps>{ann, ref(CellProps{})});
            Paragraph last = p(u"last");
            last.id = {500};
            ParagraphProps look = only(&ParagraphProps::alignment, Alignment::End);
            look.unknown = unknown;
            last.props = ref(look);
            last.propsChange = ref(PropsChange<ParagraphProps>{ann, ref(ParagraphProps{})});
            last.mark.props = ref(bold());
            last.mark.marks = inserted;
            cell.children = cell.children.insert(1, std::vector<Block>{block(last)});
        });
    });
    const auto checkCell = [&](const Cell& cell) {
        const CellProps& old = *tables::tableOf(start.document).rows[0]->cells[1]->props;
        CHECK(cell.props->shading == old.shading);
        CHECK(cell.props->verticalAlignment == old.verticalAlignment);
        CHECK(cell.props->unknown == kept);
        CHECK_FALSE(cell.marks);
        CHECK_FALSE(cell.propsChange);
        REQUIRE(cell.children.size() == 1);
        const Paragraph& content = get<Paragraph>(cell.children, 0);
        CHECK(content.text.empty());
        CHECK(content.props->alignment == Alignment::End);
        CHECK(content.props->unknown == kept);
        CHECK(content.mark.props->bold == true);
        CHECK_FALSE(content.propsChange);
        CHECK_FALSE(content.mark.marks);
    };

    const Document rows = run(start, below).document;
    const Row& line = *tables::tableOf(rows).rows[1];
    CHECK(line.props->height == fromPoints(30));
    CHECK(line.props->cantSplit == true);
    CHECK_FALSE(line.props->repeatAsHeader);
    CHECK(line.props->unknown == kept);
    CHECK_FALSE(line.marks);
    CHECK_FALSE(line.propsChange);
    checkCell(*line.cells[1]);

    const Document columns = run(start, right).document;
    const Row& first = *tables::tableOf(columns).rows[0];
    checkCell(*first.cells[2]);
    CHECK(first.props == tables::tableOf(start.document).rows[0]->props); // what is there keeps everything
    CHECK(first.marks == inserted);
}

TEST_CASE("the look of a new cell comes from its neighbour's last paragraph, however deep") {
    check(u"T(H{a} W(c{b^})) {}", below, u"T(H{a} W(c{b}) / c{^}) {}");
    check(u"T(H{a} F({x} Hc{b^}b)) {}", right, u"T(H{a} F({x} Hc{b}b)|Hc{^}b) {}");
}

TEST_CASE("a new row or cell is in the content controls that both of its neighbours are in") {
    const Ref<OpaqueXml> outer = ref(xmlOf("<w:sdt/>"));
    const Ref<OpaqueXml> inner = ref(xmlOf("<w:sdt/>"));
    const tables::Case start = withTable(tables::parse(u"a @b / c d / e f"), [&](Table& table) {
        changeRow(table, 0, [&](Row& row) { row.shells = {outer, inner}; });
        changeRow(table, 1, [&](Row& row) { row.shells = {outer}; });
        changeRow(table, 2, [&](Row& row) { row.shells = {outer, inner}; });
        changeCell(table, 0, 0, [&](Cell& cell, CellProps&) { cell.shells = {inner}; });
        changeCell(table, 0, 1, [&](Cell& cell, CellProps&) { cell.shells = {inner}; });
    });
    using Shells = std::vector<Ref<OpaqueXml>>;
    const Table lower = tables::tableOf(run(start, below).document);
    CHECK(lower.rows[1]->shells == Shells{outer});
    CHECK(lower.rows[1]->cells[0]->shells.empty());
    tables::Case second = start;
    second.selection = tables::parse(u"a b / c @d / e f").selection;
    CHECK(tables::tableOf(run(second, below).document).rows[2]->shells == Shells{outer});
    CHECK(tables::tableOf(run(start, above).document).rows[0]->shells.empty());
    CHECK(tables::tableOf(run(start, left).document).rows[0]->cells[1]->shells == Shells{inner});
    CHECK(tables::tableOf(run(start, left).document).rows[1]->cells[1]->shells.empty());
    CHECK(tables::tableOf(run(start, right).document).rows[0]->cells[2]->shells.empty());
}

TEST_CASE("everything that does not change stays the same node") {
    const auto rowsOf = [](const tables::Case& each) { return tables::tableOf(each.document).rows; };
    const tables::Case start = tables::parse(u"_a @b c / ^d e- / f g / h- i");
    const auto old = rowsOf(start);
    const auto inserted = rowsOf(run(start, below));
    CHECK(inserted[0] == old[0]);
    CHECK(inserted[2] == old[1]);
    CHECK(inserted[4] == old[3]);
    const auto deleted = rowsOf(run(start, deleteRows));
    CHECK(deleted[1] == old[2]);
    CHECK(deleted[2] == old[3]);
    const auto wider = rowsOf(run(start, right));
    CHECK(wider[0]->cells[0] == old[0]->cells[0]);
    CHECK(wider[0]->cells[3] == old[0]->cells[2]);
    CHECK(wider[3]->cells[0] == old[3]->cells[0]);
    const auto narrower = rowsOf(run(start, deleteColumns));
    CHECK(narrower[0]->cells[0] == old[0]->cells[0]);
    CHECK(narrower[1]->cells[0] == old[1]->cells[0]);
    // A shorter row is no part of it at all.
    const tables::Case ragged = tables::parse(u"a / b @c / d");
    CHECK(rowsOf(run(ragged, deleteColumns))[2] == rowsOf(ragged)[2]);
    CHECK(rowsOf(run(ragged, left))[0] == rowsOf(ragged)[0]);
}

// --- Widths

namespace {

using tables::areWidthsOfGrid;
using tables::withWidths;

TableWidth length(Emu value) { return {WidthKind::Length, value}; }
TableWidth percent(std::int64_t value) { return {WidthKind::Percent, value}; }

Emu sum(const std::vector<Emu>& widths) { return std::accumulate(widths.begin(), widths.end(), Emu{0}); }

} // namespace

TEST_CASE("inserting columns keeps the width of the table, to the last unit") {
    const tables::Case start = withWidths(tables::parse(u"@a b c / d- . / . e-"), {1000, 2000, 3001});
    REQUIRE(areWidthsOfGrid(start));
    const tables::Case result = run(start, right);
    CHECK(tables::tableOf(result.document).grid == std::vector<Emu>{857, 857, 1715, 2572}); // of 7001
    CHECK(areWidthsOfGrid(result));

    tables::Case many = start;
    for (int i = 0; i < 50; ++i) {
        many = run(many, i % 3 == 0 ? left : right);
        REQUIRE(areWidthsOfGrid(many));
        CHECK(sum(tables::tableOf(many.document).grid) == 6001);
    }
}

TEST_CASE("deleting columns makes the table narrower and leaves the other widths alone") {
    const tables::Case start = withWidths(tables::parse(u"a @b c / d- . / . e-"), {1000, 2000, 3001});
    const tables::Case result = run(start, deleteColumns);
    CHECK(tables::tableOf(result.document).grid == std::vector<Emu>{1000, 3001});
    CHECK(tables::tableOf(result.document).props->width == length(4001));
    CHECK(areWidthsOfGrid(result));
}

TEST_CASE("percentages are of the table, and add up as before") {
    const auto start = [](std::u16string_view text, const std::vector<std::int64_t>& widths) {
        return withTable(tables::parse(text), [&widths](Table& table) {
            table.props = ref(only(&TableProps::width, percent(5000)));
            for (std::size_t i = 0; i < widths.size(); ++i)
                changeCell(table, 0, i, [&](Cell&, CellProps& props) { props.width = percent(widths[i]); });
        });
    };
    const auto widthsOf = [](const tables::Case& each) {
        std::vector<std::int64_t> result;
        for (const Ref<Cell>& cell : tables::tableOf(each.document).rows[0]->cells) {
            REQUIRE(cell->props->width);
            CHECK(cell->props->width->kind == WidthKind::Percent);
            result.push_back(cell->props->width->value);
        }
        return result;
    };
    const tables::Case shorter = run(start(u"a @b c d", {1250, 1250, 1250, 1250}), deleteColumns);
    CHECK(tables::tableOf(shorter.document).props->width == percent(3750)); // of the page
    CHECK(widthsOf(shorter) == std::vector<std::int64_t>{1667, 1666, 1667});
    tables::Case longer = start(u"@a b c", {1667, 1666, 1667});
    for (int i = 0; i < 20; ++i) {
        longer = run(longer, right);
        const std::vector<std::int64_t> widths = widthsOf(longer);
        CHECK(std::accumulate(widths.begin(), widths.end(), std::int64_t{0}) == 5000);
        CHECK(tables::tableOf(longer.document).props->width == percent(5000));
    }
}

TEST_CASE("cell widths that disagree with the grid change in proportion") {
    const tables::Case start = withTable(tables::parse(u"@a b"), [](Table& table) {
        table.grid = {100, 300};
        changeCell(table, 0, 0, [](Cell&, CellProps& props) { props.width = length(1000); });
        changeCell(table, 0, 1, [](Cell&, CellProps& props) { props.width = {WidthKind::Auto, 5}; });
    });
    const Table wider = tables::tableOf(run(start, right).document);
    CHECK(wider.grid == std::vector<Emu>{80, 80, 240});
    CHECK(wider.rows[0]->cells[0]->props->width == length(800));
    CHECK(wider.rows[0]->cells[1]->props->width == length(800));
    CHECK(wider.rows[0]->cells[2]->props->width == TableWidth{WidthKind::Auto, 5});
}

TEST_CASE("a table without usable widths keeps them, and its cells shrink as if all columns were equal") {
    const std::vector<Emu> none{0, 0, 0};
    const auto start = [&](std::vector<Emu> grid) {
        return withTable(tables::parse(u"@a b c"), [&grid](Table& table) {
            table.grid = std::move(grid);
            changeCell(table, 0, 0, [](Cell&, CellProps& props) { props.width = length(4000); });
        });
    };
    const Table wider = tables::tableOf(run(start(none), right).document);
    CHECK(wider.grid == std::vector<Emu>{0, 0, 0, 0});
    CHECK(wider.rows[0]->cells[0]->props->width == length(3000));
    CHECK(wider.rows[0]->cells[1]->props->width == length(3000));
    CHECK(tables::tableOf(run(start(none), deleteColumns).document).grid == std::vector<Emu>{0, 0});

    // Beside a column without width a new one gets the mean of the others.
    CHECK(tables::tableOf(run(start({0, 100, 200}), right).document).grid ==
          std::vector<Emu>{0, 100, 67, 133});
    // What no page can hold does not overflow.
    static constexpr Emu most = std::numeric_limits<Emu>::max(); // static: some GCC want it captured else
    for (const std::vector<Emu>& grid :
         {std::vector<Emu>{most, most, most}, {-most, -1, -5}, {-1, 100, most}})
        for (const Command& command : {Command(left), Command(right), Command(deleteColumns)}) {
            tables::Case hostile = withTable(start(grid), [&](Table& table) {
                table.props = ref(only(&TableProps::width, length(most)));
                changeCell(table, 0, 1, [](Cell&, CellProps& props) { props.width = length(most); });
                changeCell(table, 0, 2, [](Cell&, CellProps& props) { props.width = percent(-most); });
            });
            const Table after = tables::tableOf(run(hostile, command).document);
            for (const Emu width : after.grid)
                CHECK((width >= -most && width <= most));
        }
}

TEST_CASE("left and right are as seen in a table from right to left") {
    const tables::Case start = withTable(tables::parse(u"@a b"), [](Table& table) {
        table.props = ref(only(&TableProps::rightToLeft, true));
    });
    const auto text = [&start](const Command& command) {
        const tables::Case result = run(start, command);
        return tables::print(result.document, result.selection);
    };
    CHECK(text(left) == "a @* b");
    CHECK(text(right) == "@* a b");
}

// --- Anchors and fields

TEST_CASE("bookmarks in what goes are removed, and the others stay") {
    tables::Case start = tables::parse(u"a @b / c d");
    // Rows 4 and 9: their paragraphs are 6, 8, 11 and 13.
    start.document = withBookmark(start.document, 1, {{6}, 0}, {{6}, 1}, u"a");
    start.document = withBookmark(start.document, 2, {{8}, 0}, {{8}, 1}, u"b");
    start.document = withBookmark(start.document, 3, {{6}, 1}, {{13}, 1}, u"over");
    const auto names = [](const tables::Case& each) {
        std::set<std::u16string> result;
        for (std::size_t i = 0; i < each.document.anchors->size(); ++i)
            result.insert(each.document.anchors->payload(i)->name);
        return result;
    };
    CHECK(names(run(start, deleteRows)) == std::set<std::u16string>{u"over"});
    CHECK(names(run(start, deleteColumns)) == std::set<std::u16string>{u"a", u"over"});
    for (const Command& command : {Command(above), Command(below), Command(left), Command(right)})
        CHECK(run(start, command).document.anchors == start.document.anchors);
}

TEST_CASE("field markers whose partners go are deleted") {
    check(u"{a<1b} T({c^=1} / {d}) {e>1f}", deleteRows, u"{ab} T({^d}) {ef}");
    check(u"{a} T({c^<1} / {d>1}) {}", deleteRows, u"{a} T({^d}) {}");
    check(u"{a<1b} T({c^=1}) {>1e}", deleteColumns, u"{ab} {^e}");
    check(u"T({<1c^>1}|{d}) {e}", deleteColumns, u"T({^d}) {e}");
}

// --- A new table

namespace {

Command insert(std::size_t rows, std::size_t columns) {
    return [rows, columns](const EditContext& context) {
        Result<Transaction> result = insertTable(context, rows, columns);
        INFO((result ? std::string() : result.error().message));
        REQUIRE(result.ok());
        CHECK(result.value().label == UndoLabel::InsertTable);
        return std::move(result).value();
    };
}

std::string refusal(const Document& document, const Selection& selection, std::size_t rows,
                    std::size_t columns) {
    Editor editor(document);
    REQUIRE(editor.setSelection(selection).ok());
    const Result<Transaction> result = insertTable(editor.context(), rows, columns);
    return result ? "none" : result.error().message;
}
std::string refusal(std::u16string_view text, std::size_t rows, std::size_t columns) {
    const Marked start = parse(text);
    return refusal(start.document, start.selection, rows, columns);
}

// The table that the caret is in after insertTable() at the selection.
Ref<Table> newTable(const Document& document, const Selection& selection, std::size_t columns) {
    Editor editor(document);
    REQUIRE(editor.setSelection(selection).ok());
    REQUIRE(editor.run(insert(2, columns)(editor.context())).ok());
    const std::optional<TableArea> area = touchedArea(editor.document(), editor.selection());
    REQUIRE(area);
    const TableArea found = area.value_or(TableArea());
    CHECK(found.firstRow == 0);
    CHECK(found.firstColumn == 0);
    return found.table;
}
Emu newWidth(const Document& document, const Selection& selection) {
    return sum(newTable(document, selection, 3)->grid);
}

SectionProps page(Emu width, Emu margin) {
    SectionProps result;
    result.pageWidth = width;
    result.marginLeft = result.marginRight = margin;
    return result;
}

} // namespace

TEST_CASE("a new table comes before the paragraph, or between its halves") {
    check(u"{^}", insert(1, 1), u"T({^}) {}");
    check(u"{a} {^} {b}", insert(2, 2), u"{a} T({^}|{} / {}|{}) {} {b}");
    check(u"Hc{a^b}S", insert(1, 2), u"Hc{a} T({^}|{}) Hc{b}S");
    check(u"H{ab^}", insert(1, 1), u"H{ab} T({^}) H{}");
    check(u"H{^ab}", insert(1, 1), u"T({^}) H{ab}");
    check(u"T({a^}) {}", insert(1, 1), u"T({a} T({^}) {}) {}");
    check(u"W({^})", insert(1, 1), u"W(T({^}) {})");
    for (const StoryKind kind :
         {StoryKind::Header, StoryKind::Footer, StoryKind::Footnote, StoryKind::Comment})
        check(u"{a^b}", insert(1, 1), u"{a} T({^}) {b}", kind);
}

TEST_CASE("a paragraph stays between two tables and at the start of a contents list") {
    check(u"T({a}) {^}", insert(1, 1), u"T({a}) {} T({^}) {}");
    check(u"T({a}) {^b}", insert(1, 1), u"T({a}) {} T({^}) {b}");
    check(u"F({^a}) {}", insert(1, 1), u"F({} T({^}) {a}) {}");
    check(u"F(W({^}) {}) {}", insert(1, 1), u"F(W({} T({^}) {}) {}) {}");
}

TEST_CASE("the paragraph that only keeps two tables apart is plain") {
    check(u"T({a}) H{^b}", insert(1, 1), u"T({a}) {} T({^}) H{b}");
    check(u"T({a}) H{^}", insert(1, 1), u"T({a}) {} T({^}) H{}");
    check(u"T({a}) Hc{^b}S {}", insert(1, 1), u"T({a}) {} T({^}) Hc{b}S {}");
    check(u"F(H{^a}) {}", insert(1, 1), u"F({} T({^}) H{a}) {}");
    check(u"T({a}) H{b^c}", insert(1, 1), u"T({a}) H{b} T({^}) H{c}"); // a half, not a separator
    check(u"T({a}) cin1l2{^b}b", insert(1, 1), u"T({a}) {} T({^}) cin1l2{b}b");
}

TEST_CASE("a new table takes the place of the selection") {
    check(u"{a[bc]d}", insert(1, 1), u"{a} T({^}) {d}");
    check(u"{a[b} c{c]d}", insert(1, 1), u"{a} T({^}) {d}");
    check(u"T({[a}) {b]}", insert(1, 1), u"T({^}) {}");
    check(u"{a[b} T({c]d}) {}", insert(1, 1), u"{a} T({^}) {} T({d}) {}");
    check(u"{a} {[b]} {c}", insert(1, 1), u"{a} T({^}) {} {c}");
}

TEST_CASE("a new table has visible borders and equal columns with the widths of the grid") {
    const Marked start = parse(u"{^}");
    const Ref<Table> table = newTable(start.document, start.selection, 7);
    for (const auto member : {&TableProps::borderTop, &TableProps::borderBottom, &TableProps::borderStart,
                              &TableProps::borderEnd, &TableProps::borderInsideH, &TableProps::borderInsideV})
        CHECK((*table->props).*member == Border{BorderStyle::Single, 4, 0, {}});
    CHECK(table->rows.size() == 2);
    const auto [least, most] = std::ranges::minmax(table->grid);
    CHECK(most - least <= 1);
    for (const Ref<Row>& row : table->rows)
        for (std::size_t i = 0; i < 7; ++i)
            CHECK(row->cells[i]->props->width == length(table->grid[i]));
}

TEST_CASE("a new table fills the text of its section") {
    const auto width = [](std::u16string_view text, std::vector<SectionProps> sections) {
        Marked start = parse(text);
        BlockList blocks = body(start.document);
        for (std::size_t i = 0; i < blocks.size(); ++i) {
            if (!std::holds_alternative<Ref<Paragraph>>(blocks.at(i)) ||
                !get<Paragraph>(blocks, i).mark.sectionBreak)
                continue;
            Paragraph changed = get<Paragraph>(blocks, i);
            changed.mark.sectionBreak = ref(sections.front());
            sections.erase(sections.begin());
            blocks = blocks.replace(i, ref(std::move(changed)));
        }
        start.document = withBody(start.document, blocks);
        start.document.finalSection = ref(sections.at(0));
        return newWidth(start.document, start.selection);
    };
    CHECK(width(u"{^}", {page(10000, 1000)}) == 8000);
    CHECK(width(u"{^}S {a}S {b}", {page(10000, 1000), page(20000, 0), page(30000, 0)}) == 8000);
    CHECK(width(u"{x}S {^} {a}S {b}", {page(10000, 1000), page(20000, 0), page(30000, 0)}) == 20000);
    CHECK(width(u"{x}S {a}S W({^})", {page(10000, 1000), page(20000, 0), page(30000, 0)}) == 30000);
    SectionProps columns = page(10000, 1000);
    columns.gutter = 500;
    columns.columnCount = 3;
    columns.columnSpacing = 300;
    CHECK(width(u"{^}", {columns}) == 2300);
    columns.unequalColumns = std::vector<Column>{{4000, 100}, {1500, 0}};
    CHECK(width(u"{^}", {columns}) == 1500);                               // it fits into each of them
    CHECK(width(u"{^}", {SectionProps{}}) == fromTwips(12240 - 2 * 1440)); // Word's page
    // No room at all, and nonsense.
    constexpr Emu most = std::numeric_limits<Emu>::max();
    for (SectionProps odd : {page(1000, 1000), page(-most, most), page(most, -most), page(0, 0)}) {
        CHECK(width(u"{^}", {odd}) > 0);
        odd.columnCount = std::numeric_limits<std::uint32_t>::max();
        odd.columnSpacing = most;
        CHECK(width(u"{^}", {odd}) > 0);
    }
}

TEST_CASE("a new table in a header or a note is as wide as the text of the section that shows it") {
    Marked start = parse(u"{a}S {b#}S {c}");
    Paragraph line = p();
    line.id = {300000};
    start.document = withStory(start.document, {{9}, StoryKind::Header, blocks(line), {}});
    BlockList blocks = body(start.document);
    Paragraph first = get<Paragraph>(blocks, 0);
    first.mark.sectionBreak = ref(page(10000, 0));
    Paragraph second = get<Paragraph>(blocks, 1);
    SectionProps shown = page(20000, 0);
    shown.headerFirst = StoryId{9};
    second.mark.sectionBreak = ref(shown);
    start.document = withBody(start.document, blocks.replace(0, block(first)).replace(1, block(second)));
    start.document.finalSection = ref(page(30000, 0));
    CHECK(newWidth(start.document, {{{300000}, 0}, {{300000}, 0}}) == 20000);
    CHECK(newWidth(start.document, {{{200000}, 0}, {{200000}, 0}}) == 20000); // the note
}

TEST_CASE("a new table fills the cell around it") {
    const auto start = [](std::u16string_view text, std::vector<Emu> grid, const TableProps& props = {}) {
        return withTable(tables::parse(text), [&](Table& table) {
            table.grid = std::move(grid);
            table.props = ref(props);
        });
    };
    const Emu margins = 2 * fromTwips(108); // what no margin at all means
    const auto width = [](const tables::Case& each) { return newWidth(each.document, each.selection); };
    CHECK(width(start(u"a @b- / c d", {1, 200000, 300000})) == 500000 - margins);
    TableProps narrow;
    narrow.marginStart = 100;
    narrow.marginEnd = 200;
    CHECK(width(start(u". @b", {1, 200000}, narrow)) == 199700);
    const tables::Case own = withTable(start(u"@a", {200000}, narrow), [](Table& table) {
        changeCell(table, 0, 0, [](Cell&, CellProps& props) { props.marginEnd = 50; });
    });
    CHECK(width(own) == 199850);
    CHECK(width(start(u"@a", {1000})) == 1000); // margins that leave nothing do not count
    // Without widths the columns share what is around the table.
    CHECK(width(start(u"a @b-- / c d", {0, 0, 0, 0}, narrow)) == fromTwips(9360) * 3 / 4 - 300);
}

TEST_CASE("a table that breaks a limit is refused by the name of the limit") {
    CHECK(refusal(u"{^}", 0, 1) == "a table needs at least one row and one column");
    CHECK(refusal(u"{^}", 1, 0) == "a table needs at least one row and one column");
    CHECK(refusal(u"{^}", 1, DocumentLimits().tableColumns) == "none");
    CHECK(refusal(u"{^}", 1, DocumentLimits().tableColumns + 1) == "table columns: at most 1024");
    CHECK(refusal(u"{^}", maxNewTableCells, 1) == "none");
    const std::string tooMany = "cells of a new table: at most 100000";
    CHECK(refusal(u"{^}", maxNewTableCells + 1, 1) == tooMany);
    CHECK(refusal(u"{^}", maxNewTableCells / 1000 + 1, 1000) == tooMany);
    CHECK(refusal(u"{^}", std::numeric_limits<std::size_t>::max(), 1024) == tooMany);
    CHECK(refusal(u"{^}", std::numeric_limits<std::size_t>::max() / 2 + 1, 2) == tooMany);

    const auto nested = [](std::size_t depth) {
        std::u16string text = u"{^}";
        for (std::size_t i = 0; i < depth; ++i)
            text.insert(0, i % 2 == 0 ? u"T(" : u"W(").append(i % 2 == 0 ? u") {}" : u")");
        return text;
    };
    CHECK(refusal(nested(DocumentLimits().blockNesting - 1), 1, 1) == "none");
    CHECK(refusal(nested(DocumentLimits().blockNesting), 1, 1) ==
          "nesting of tables, content controls and contents lists: at most 32");
}

TEST_CASE("a table cannot be inside an inline content control") {
    const std::string message = "a table cannot be inside an inline content control";
    CHECK(refusal(u"{a(b^c)}", 1, 1) == message);
    CHECK(refusal(u"{a([bc])}", 1, 1) == message);
    CHECK(refusal(u"{a[} {(b]c)}", 1, 1) == "none"); // of which the start is deleted
    check(u"{a(bc)^}", insert(1, 1), u"{a(bc)} T({^}) {}");
    check(u"{a^(bc)}", insert(1, 1), u"{a} T({^}) {(bc)}");
}

TEST_CASE("columns beyond the limit are refused by the name of the limit") {
    // As many as are touched: twice 513 are too many, and twice 512 are not.
    const std::u16string wide(DocumentLimits().tableColumns / 2 - 1, u'-');
    const tables::Case start = tables::parse(u"[a" + wide + u" ]b");
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    const Result<Transaction> refused = insertColumns(editor.context(), ColumnSide::Left);
    REQUIRE_FALSE(refused.ok());
    CHECK(refused.error().code == ErrorCode::LimitExceeded);
    CHECK(refused.error().message == "table columns: at most 1024");
    run(tables::parse(u"[a" + wide.substr(1) + u" ]b"), left);
}

TEST_CASE("each command says what undoing it means") {
    const tables::Case start = tables::parse(u"@a b / c d");
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    CHECK(above(editor.context()).label == UndoLabel::InsertRows);
    CHECK(deleteRows(editor.context()).label == UndoLabel::DeleteRows);
    CHECK(left(editor.context()).label == UndoLabel::InsertColumns);
    CHECK(deleteColumns(editor.context()).label == UndoLabel::DeleteColumns);
}

} // namespace de::test::table_commands
