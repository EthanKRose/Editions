#include "core/base/document_limits.h"
#include "core/commands/resolve_revisions.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/model/validate.h"
#include "core/model/walk.h"
#include "support/commands.h"
#include "support/fields.h"
#include "support/slices.h"
#include "support/table_notation.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Merging and splitting cells, as text (support/table_notation.h).
namespace de::test::merge_cells {

namespace {

Result<Transaction> resultOf(const tables::Case& start, const auto& command, bool isTracking = false) {
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    editor.setAuthor(u"Ann");
    editor.setTracking(isTracking);
    return command(editor.context());
}

// `isTracked`: the command is another one, for which tracking makes a difference.
tables::Case run(const tables::Case& start, const auto& command, bool isTracked = false) {
    REQUIRE(validate(start.document).empty());
    std::optional<tables::Case> result;
    for (const bool isTracking : {true, false}) { // which makes no difference here
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setAuthor(u"Ann");
        editor.setTracking(isTracking);
        const Result<Transaction> made = command(editor.context());
        INFO((made ? std::string() : made.error().message));
        REQUIRE(made.ok());
        const Result<void> done = editor.run(made.value());
        INFO((done ? std::string() : done.error().message));
        REQUIRE(done.ok());
        CHECK(validate(editor.document()).empty());
        const tables::Case now{editor.document(), editor.selection()};
        REQUIRE(editor.undo());
        CHECK(editor.document() == start.document);
        REQUIRE(editor.redo());
        CHECK(editor.document() == now.document);
        if (result && !isTracked)
            CHECK(tables::print(result->document, result->selection) ==
                  tables::print(now.document, now.selection));
        result = now;
    }
    return result.value_or(tables::Case());
}

// The paragraphs of the cell, with | between them.
std::string textsOf(const Document& document, std::size_t row, std::size_t cell) {
    std::string result;
    walk(tables::tableOf(document).rows.at(row)->cells.at(cell)->children,
         [&result](BlockId /*id*/, const Paragraph* paragraph) {
             if (paragraph)
                 result += (result.empty() ? "" : "|") + tables::printText(*paragraph);
         });
    return result;
}

// What the table is, and what the first cell of the row in which the merged one is says.
void checkMerge(std::u16string_view before, const std::string& after, const std::string& texts,
                std::size_t row = 0, std::size_t cell = 0) {
    const tables::Case start = tables::parse(before);
    INFO("before: " << tables::print(start.document, start.selection));
    const tables::Case result = run(start, mergeCells);
    CHECK(tables::print(result.document, result.selection) == after);
    CHECK(textsOf(result.document, row, cell) == texts);
}

void checkSplit(std::u16string_view before, std::size_t rows, std::size_t columns, const std::string& after) {
    const tables::Case start = tables::parse(before);
    INFO("before: " << tables::print(start.document, start.selection));
    const tables::Case result =
        run(start, [&](const EditContext& context) { return splitCell(context, rows, columns); });
    CHECK(tables::print(result.document, result.selection) == after);
}

std::string reason(const Result<Transaction>& result) { return result ? "" : result.error().message; }

tables::Case withCellProps(const tables::Case& start, std::size_t row, std::size_t cell, const auto& change) {
    return tables::withTable(start, [&](Table& table) {
        tables::changeRow(table, row, [&](Row& line) {
            Cell changed = *line.cells.at(cell);
            CellProps props = *changed.props;
            change(props);
            changed.props = ref(props);
            line.cells.at(cell) = ref(changed);
        });
    });
}
const CellProps& propsOf(const tables::Case& given, std::size_t row, std::size_t cell) {
    return *tables::tableOf(given.document).rows.at(row)->cells.at(cell)->props;
}

} // namespace

// --- Merging

TEST_CASE("merged cells are one, with the text of all in reading order") {
    checkMerge(u"[a ]b c / d e f", "@a- c / d e f", "a|b");
    checkMerge(u"]a b c / d [e f", "@_a- c / ^*- f", "a|b|d|e");
    checkMerge(u"a b c / d [e f / g h ]i", "a b c / d @_e- / g ^*-", "e|f|h|i", 1, 1);
    checkMerge(u"[a b / ]c d", "@_a b / ^* d", "a|c");
}

TEST_CASE("an empty cell adds nothing to a merged one, and only empty ones leave one empty paragraph") {
    checkMerge(u"[* a / * ]b", "@_a- / ^*-", "a|b");
    checkMerge(u"[* ]* / a b", "@*- / a b", "*");
}

TEST_CASE("a selection that cuts a merged cell takes all of it") {
    checkMerge(u"a b- c / [d ]e f g", "a b- c / @d- f g", "d|e", 1);
    checkMerge(u"a b- c / [d e f / g ]h i", "a b- c / @_d- f / ^*- i", "d|e|g|h", 1);
    checkMerge(u"[a b- c / d ]e f g", "@_a-- c / ^*-- g", "a|b|d|e|f");
    checkMerge(u"[a _b c / d ^* f / ]g h i", "@_a _b c / ^* ^* f / ^* h i", "a|d|g"); // one beside the area
    checkMerge(u"[a ]_b c / d ^* f / g h i", "@_a- c / ^*- f / g h i", "a|b|d");
    // Each merge shows the next one, up to the whole table.
    checkMerge(u"_a b _c / ^* _d ^* / [e ^* ]f", "@_a-- / ^*-- / ^*--", "a|b|c|d|e|f");
}

TEST_CASE("columns that a row leaves empty become part of a merged cell") {
    checkMerge(u". [a / ]b c", "@_a- / ^*-", "a|b|c");
    checkMerge(u"[a b / ]c .", "@_a b / ^* .", "a|c");
    checkMerge(u"[a b / c- / ]d .", "@_a- / ^*- / ^*-", "a|b|c|d");
    const tables::Case start = tables::parse(u". . [a / b c ]d");
    CHECK(reason(resultOf(start, mergeCells)) == "");
    CHECK(reason(resultOf(tables::parse(u"[a . . / b c d / e ]f g"), mergeCells)).empty());
    CHECK(reason(resultOf(tables::parse(u"a b [c / d . . / e f ]g"), mergeCells)) ==
          "a row has no cell there, so that these cells cannot be one");
}

TEST_CASE("a range whose ends change places when cells are merged covers all that it touched") {
    // From b to c, which comes before it then.
    tables::Case start = tables::parse(u"[a b / ]c d");
    start.document = withBookmark(start.document, 1, {{8}, 1}, {{11}, 0}, u"over");
    const tables::Case result = run(start, mergeCells);
    CHECK(tables::print(result.document, result.selection) == "@_a b / ^* d");
    REQUIRE(result.document.anchors->find({1}));
    const Anchor over = result.document.anchors->find({1})->anchor;
    CHECK(over.start == Position{{11}, 0});
    CHECK(over.end == Position{{8}, 1});
}

TEST_CASE("what was in an empty cell goes to the next text of the merged one, or else to its end") {
    const auto merged = [](std::u16string_view text, Position from, Position to) {
        tables::Case start = tables::parse(text);
        start.document = withBookmark(start.document, 1, from, to, u"mark");
        const std::optional<AnchorRecord> kept = run(start, mergeCells).document.anchors->find({1});
        REQUIRE(kept);
        return std::pair(kept->anchor.start, kept->anchor.end);
    };
    using Ends = std::pair<Position, Position>;
    CHECK(merged(u"[* a / c ]d", {{6}, 0}, {{8}, 1}) == Ends({{8}, 0}, {{8}, 1}));
    CHECK(merged(u"[a * / c ]d", {{6}, 1}, {{8}, 0}) == Ends({{6}, 1}, {{11}, 0}));
    CHECK(merged(u"[a b / c ]*", {{6}, 1}, {{13}, 0}) == Ends({{6}, 1}, {{11}, 1}));
    CHECK(merged(u"[* ]* / c d", {{6}, 0}, {{8}, 0}) == Ends({{6}, 0}, {{6}, 0}));
}

TEST_CASE("a merged cell looks like the first one, as wide as all, with the edge of the last one") {
    tables::Case start = tables::withWidths(tables::parse(u"[a b ]c d"),
                                            {fromPoints(10), fromPoints(20), fromPoints(30), fromPoints(40)});
    const Border edge{BorderStyle::Double, 8, 0, {}};
    start = withCellProps(start, 0, 0, [](CellProps& props) { props.marginTop = 77; });
    start = withCellProps(start, 0, 2, [&](CellProps& props) {
        props.borderEnd = edge;
        props.marginTop = 5;
    });
    const tables::Case result = run(start, mergeCells);
    CHECK(tables::print(result.document, result.selection) == "@a-- d");
    CellProps wanted;
    wanted.gridSpan = 3;
    wanted.width = TableWidth{WidthKind::Length, fromPoints(60)};
    wanted.marginTop = 77;
    wanted.borderEnd = edge;
    CHECK(propsOf(result, 0, 0) == wanted);
}

TEST_CASE("merging refuses what would lose text or be no cell") {
    const std::string several = "select several cells of a table to merge them";
    CHECK(reason(resultOf(tables::parse(u"@a b"), mergeCells)) == several);
    CHECK(reason(resultOf(tables::parse(u"[_a b / ]^* c"), mergeCells)) == several);
    CHECK(reason(resultOf(tables::parse(u"a b"), mergeCells)) == several); // the caret is before the table
    const std::string marked =
        "the first of these cells is inserted or deleted, and others are not: accept or reject that first";
    for (const std::u16string_view text : {u"[+a ]b", u"[&a ]%b", u"+: [a b / ]c d", u"%: [a / +: ]b"})
        CHECK(reason(resultOf(tables::parse(text), mergeCells)) == marked);

    checkMerge(u"[+a ]&b c", "@+a- c", "a|b");
    checkMerge(u"[+a ]* c", "@+a- c", "a");
    checkMerge(u"[a ]%b c", "@a- c", "a|b");
    checkMerge(u"+: [a b / ]+c d", "+: @_a b / ^* d", "a|c"); // inserted either way
}

TEST_CASE("tracked changes inside merged cells stay, and can be accepted and rejected") {
    tables::Case start = tables::withTable(tables::parse(u"[a ]b"), [](Table& table) {
        tables::changeRow(table, 0, [](Row& row) {
            Cell cell = *row.cells.at(1);
            Paragraph text = p({deleted(r(u"x")), r(u"y")});
            text.id = blockId(cell.children.at(0));
            cell.children = blocks(text);
            row.cells.at(1) = ref(cell);
        });
    });
    const tables::Case result = run(start, mergeCells);
    CHECK(textsOf(result.document, 0, 0) == "a|xy");
    for (const auto& [resolution, text] :
         {std::pair(Resolution::Accept, "a|y"), std::pair(Resolution::Reject, "a|xy")}) {
        Editor editor(result.document);
        REQUIRE(editor.run(resolveRevisions(editor.context(), {}, resolution)).ok());
        CHECK(textsOf(editor.document(), 0, 0) == text);
        CHECK(tables::tableOf(editor.document()).rows[0]->cells.size() == 1);
    }
}

TEST_CASE("a field that goes on in other cells keeps cells from being merged") {
    const auto merge = [](std::u16string_view text) {
        const Marked start = parse(text);
        return resultOf({start.document, start.selection}, mergeCells);
    };
    CHECK(reason(merge(u"T({[a}|{<1b=1c} / {d>1]}|{e}) {}")) ==
          "a field goes on from one of these cells to another place, and would be cut");
    check(
        u"T({a}|{[<1b=1c} / {d>1]}|{e}) {}",
        [](const EditContext& context) { return mergeCells(context).value(); },
        u"T({^a} {<1b=1c} {d>1} {e} / {}) {}");
}

// --- Splitting

TEST_CASE("a cell is split into columns, and those above and below span them") {
    checkSplit(u"a b / @c d", 1, 2, "a- b / @c * d");
    checkSplit(u"a @b- / c d e", 1, 2, "a @b * / c d e");      // at the edge that is there
    checkSplit(u"a @b- / c d e", 1, 3, "a @b *- * / c d- e-"); // a third is no edge that is there
    checkSplit(u"@_a b / ^* c / d e", 1, 2, "@_a _* b / ^* ^* c / d- e");
    checkSplit(u". b / @c d", 1, 2, ". . b / @c * d");
    checkSplit(u"@a b / c .", 1, 3, "@a * * b / c-- .");
}

TEST_CASE("a cell is split into rows, and those beside it go on") {
    checkSplit(u"@a b / c d", 2, 1, "@a _b / * ^* / c d");
    checkSplit(u"@_a b / ^* c / d e", 2, 1, "@a b / * c / d e");
    checkSplit(u"@_a b / ^* c / ^* d", 2, 1, "@_a b / ^* c / * d");
    checkSplit(u"@_a b / ^* c", 3, 1, "@a _b / * ^* / * c");
    checkSplit(u"@a _b / c ^*", 2, 1, "@a _b / * ^* / c ^*");
    checkSplit(u". @a b .", 2, 1, ". @a _b . / . * ^* .");
}

TEST_CASE("a cell is split into rows and columns at once, and a merged one is so given back") {
    checkSplit(u"a @b", 2, 2, "_a @b * / ^* * *");
    checkSplit(u"@_a- b / ^*- c", 2, 2, "@a * b / * * c");
    const auto nothing = [](const EditContext& context) { return splitCell(context, 1, 1); };
    CHECK(resultOf(tables::parse(u"@_a- b / ^*- c"), nothing).value().steps.empty());
    for (const std::u16string_view text : {u"[* * d / * ]* e / f g h", u"d [* * / a * * / b * ]* / e f g"}) {
        const tables::Case start = tables::parse(text);
        const std::size_t rows = text[0] == u'[' ? std::size_t{2} : std::size_t{3};
        const tables::Case merged = run(start, mergeCells);
        const tables::Case result =
            run(merged, [&](const EditContext& context) { return splitCell(context, rows, 2); });
        CHECK(tables::print(result.document, {}) == tables::print(start.document, {}));
    }
}

TEST_CASE("new cells look like the split one, share its size and are tracked like it") {
    tables::Case start = tables::withWidths(tables::parse(u"@+a b / c d"), {fromPoints(30), fromPoints(20)});
    start = withCellProps(start, 0, 0, [](CellProps& props) { props.marginTop = 77; });
    start = tables::withTable(start, [](Table& table) {
        tables::changeRow(table, 0, [](Row& row) {
            RowProps props = *row.props;
            props.height = fromPoints(40);
            props.repeatAsHeader = true;
            row.props = ref(props);
        });
    });
    const tables::Case result =
        run(start, [](const EditContext& context) { return splitCell(context, 2, 3); });
    CHECK(tables::print(result.document, result.selection) == "@+a +* +* _b / +* +* +* ^* / c-- d");
    const Table& table = tables::tableOf(result.document);
    CHECK(table.grid == std::vector<Emu>{fromPoints(10), fromPoints(10), fromPoints(10), fromPoints(20)});
    for (const std::size_t row : {0U, 1U}) {
        CHECK(table.rows[row]->props->height == fromPoints(20));
        CHECK(table.rows[row]->props->repeatAsHeader == true);
        for (const std::size_t cell : {0U, 1U, 2U}) {
            CHECK(propsOf(result, row, cell).marginTop == 77);
            CHECK(propsOf(result, row, cell).width == TableWidth{WidthKind::Length, fromPoints(10)});
        }
    }
    CHECK(propsOf(result, 2, 0).width == TableWidth{WidthKind::Length, fromPoints(30)});
}

TEST_CASE("an edge that is nearly where a new one would be is used") {
    const tables::Case start = tables::withWidths(tables::parse(u"@a- / b c"), {1000000, 1010000});
    const tables::Case result =
        run(start, [](const EditContext& context) { return splitCell(context, 1, 2); });
    CHECK(tables::print(result.document, result.selection) == "@a * / b c");
}

TEST_CASE("rows and columns that go through merged and split cells keep them right") {
    const tables::Case merged = run(tables::parse(u"a b c d / e [f g h / i j ]k l / m n o p"), mergeCells);
    CHECK(tables::print(merged.document, merged.selection) == "a b c d / e @_f- h / i ^*- l / m n o p");
    const auto then = [](const tables::Case& start, std::size_t row, std::size_t cell, const auto& command) {
        const Position caret{
            blockId(tables::tableOf(start.document).rows.at(row)->cells.at(cell)->children.at(0)), 0};
        const tables::Case result = run({start.document, {caret, caret}}, command, true);
        return tables::print(result.document, {});
    };
    const auto below = [](const EditContext& context) { return insertRows(context, RowSide::Below); };
    const auto right = [](const EditContext& context) { return insertColumns(context, ColumnSide::Right); };
    CHECK(then(merged, 1, 0, below) == "a b c d / e _f- h / * ^*- * / i ^*- l / m n o p");
    CHECK(then(merged, 0, 1, right) == "a b * c d / e _f-- h / i ^*-- l / m n * o p");
    CHECK(then(merged, 0, 1, deleteColumns) == "a c d / e _f h / i ^* l / m o p");
    CHECK(then(merged, 1, 0, deleteRows) == "a b c d / i _f- l / m n o p"); // the text stays

    const tables::Case split = run(tables::parse(u"a @b / c d"),
                                   [](const EditContext& context) { return splitCell(context, 2, 2); });
    CHECK(tables::print(split.document, split.selection) == "_a @b * / ^* * * / c d-");
    CHECK(then(split, 0, 1, below) == "_a b * / ^* * * / ^* * * / c d-");
    CHECK(then(split, 0, 1, deleteRows) == "_a * * / c d-");
    CHECK(then(split, 0, 2, deleteColumns) == "_a b / ^* * / c d");
    CHECK(then(split, 0, 2, right) == "_a b * * / ^* * * * / c d- *"); // whose edge it is
}

TEST_CASE("splitting refuses what cannot be") {
    const auto why = [](std::u16string_view text, std::size_t rows, std::size_t columns) {
        return reason(resultOf(tables::parse(text), [&](const EditContext& context) {
            return splitCell(context, rows, columns);
        }));
    };
    const std::string one = "put the caret into one cell of a table to split it";
    CHECK(why(u"a b", 2, 2) == one);
    CHECK(why(u"[a ]b", 2, 2) == one);
    CHECK(why(u"@a b", 0, 2) == "a cell needs at least one row and one column");
    CHECK(why(u"@a b", 2, 0) == "a cell needs at least one row and one column");
    constexpr std::size_t most = DocumentLimits().tableColumns;
    CHECK(why(u"@a b", 1, most) == "table columns: at most 1024");
    CHECK(why(u"@a b", 1, SIZE_MAX) == "table columns: at most 1024");
    CHECK(why(u"@a b", SIZE_MAX, 2) == "new cells: at most 100000");
    CHECK(why(u"@a b", 50'001, 1) == "new cells: at most 100000");
    CHECK(why(u"@a b", 1, 73) == "the cell is too narrow for so many columns");
    CHECK(why(u"@a b", 1, 72).empty());
}

} // namespace de::test::merge_cells
