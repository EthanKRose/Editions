#include "core/commands/table_format.h"

#include "core/commands/cell_borders.h"
#include "core/commands/resolve_revisions.h"
#include "core/commands/tables.h"
#include "support/commands.h"
#include "support/table_notation.h"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

// Formatting of tables, rows and cells, as text (support/table_notation.h).
namespace de::test::table_format {

namespace {

const Shading grey{ShadingPattern::Clear, 0, {}, {false, 0x808080}};

// An editor on a table, with tracking on if there is an author.
struct Session {
    explicit Session(const tables::Case& start, std::u16string_view author = {}) : editor(start.document) {
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(!author.empty());
        editor.setAuthor(author);
    }
    explicit Session(std::u16string_view text, std::u16string_view author = {})
        : Session(tables::parse(text), author) {}

    // Runs it as one step or none, and undoes and redoes it.
    void run(const Transaction& transaction) {
        CHECK(transaction.steps.size() <= 1);
        const Document before = editor.document();
        const Selection selection = editor.selection();
        const Result<void> done = editor.run(transaction);
        INFO((done ? std::string() : done.error().message));
        REQUIRE(done.ok());
        CHECK(validate(editor.document()).empty());
        CHECK(editor.selection() == selection);
        if (transaction.steps.empty())
            return;
        const Document after = editor.document();
        REQUIRE(editor.undo());
        CHECK(editor.document() == before);
        REQUIRE(editor.redo());
        CHECK(editor.document() == after);
    }
    void resolve(Resolution resolution) {
        REQUIRE(editor.run(resolveRevisions(editor.context(), {}, resolution)).ok());
    }
    const Table& table() const { return tables::tableOf(editor.document()); }

    // "x" for each cell for which it holds, "-" for the others, rows with "/" between them.
    std::string cells(const std::function<bool(const Cell&)>& test) const {
        std::string result;
        for (const Ref<Row>& row : table().rows) {
            if (row != table().rows.front())
                result += '/';
            for (const Ref<Cell>& cell : row->cells)
                result += test(*cell) ? "x" : "-";
        }
        return result;
    }
    std::string shaded() const {
        return cells([](const Cell& cell) { return cell.props->shading == grey; });
    }

    Editor editor;
};

CellPropsPatch shade() { return CellPropsPatch().set(&CellProps::shading, grey); }
RowPropsPatch header() { return RowPropsPatch().set(&RowProps::repeatAsHeader, true); }
TablePropsPatch centre() { return TablePropsPatch().set(&TableProps::alignment, Alignment::Center); }

} // namespace

TEST_CASE("cell formatting changes the cells in the touched rows and columns") {
    const auto shaded = [](std::u16string_view text) {
        Session s(text);
        s.run(applyCellProps(s.editor.context(), shade()));
        return s.shaded();
    };
    CHECK(shaded(u"a @b / c d") == "-x/--");
    CHECK(shaded(u"a [b c / d e ]f / g h i") == "-xx/-xx/---");
    CHECK(shaded(u"a b / @_c d / ^e f") == "--/x-/x-"); // all of a merge
    CHECK(shaded(u"a- b / c @d e") == "--/-x-");
    CHECK(shaded(u"a- b / c [d e / f g ]h") == "--/-xx/-xx");
    CHECK(shaded(u"[a b c / d- e / f ]g h") == "xx-/x-/xx-"); // a cell that reaches out of the area
}

TEST_CASE("cell formatting leaves the grid alone and does nothing outside a table") {
    Session s(u"@_a- b / ^c- d");
    CellPropsPatch patch = shade();
    patch.set(&CellProps::gridSpan, 1U).clear(&CellProps::verticalMerge).set(&CellProps::width, TableWidth{});
    s.run(applyCellProps(s.editor.context(), patch));
    CHECK(tables::print(s.editor.document(), s.editor.selection()) == "@_a- b / ^c- d");
    CHECK(s.shaded() == "x-/x-");
    CHECK(applyCellProps(s.editor.context(), shade()).steps.empty()); // nothing new

    Session outside(u"a b");
    CHECK(applyCellProps(outside.editor.context(), shade()).steps.empty());
    CHECK(applyRowProps(outside.editor.context(), header()).steps.empty());
    CHECK(applyTableProps(outside.editor.context(), centre()).steps.empty());
    CHECK_FALSE(tableLookOf(outside.editor.context()));
}

TEST_CASE("row formatting changes the touched rows, but not what they leave empty") {
    Session s(u". [a b / c d ]e / f g h");
    RowPropsPatch patch = header();
    patch.clear(&RowProps::gridBefore).set(&RowProps::gridAfter, 7U);
    s.run(applyRowProps(s.editor.context(), patch));
    CHECK(s.table().rows[0]->props->repeatAsHeader == true);
    CHECK(s.table().rows[1]->props->repeatAsHeader == true);
    CHECK_FALSE(s.table().rows[2]->props->repeatAsHeader);
    CHECK(s.table().rows[0]->props->gridBefore == 1U);
    CHECK_FALSE(s.table().rows[0]->props->gridAfter);
}

TEST_CASE("table formatting changes the innermost table with the selection") {
    Session s(u"a [b / c ]d");
    s.run(applyTableProps(s.editor.context(), centre()));
    CHECK(s.table().props->alignment == Alignment::Center);
    CHECK(s.table().grid == std::vector<Emu>{fromPoints(72), fromPoints(72)});
}

TEST_CASE("tracked table formatting records the first old properties once") {
    Session s(u"a @b / c d", u"Ann");
    const Document start = s.editor.document();
    s.run(applyTableProps(s.editor.context(), centre()));
    s.run(applyRowProps(s.editor.context(), header()));
    s.run(applyCellProps(s.editor.context(), shade()));
    s.run(applyCellProps(s.editor.context(),
                         CellPropsPatch().set(&CellProps::verticalAlignment, VerticalAlignment::Center)));
    const Cell& cell = *s.table().rows[0]->cells[1];
    REQUIRE(s.table().propsChange);
    REQUIRE(s.table().rows[0]->propsChange);
    REQUIRE(cell.propsChange);
    CHECK(s.table().propsChange->info->author == u"Ann");
    CHECK_FALSE(cell.propsChange->old->shading);
    CHECK_FALSE(cell.propsChange->old->verticalAlignment);
    CHECK_FALSE(s.table().rows[0]->cells[0]->propsChange);
    CHECK_FALSE(s.table().rows[1]->propsChange);

    SECTION("rejecting gives the old ones back") {
        s.resolve(Resolution::Reject);
        CHECK(s.editor.document() == start);
    }
    SECTION("accepting keeps the new ones") {
        s.resolve(Resolution::Accept);
        CHECK(s.shaded() == "-x/--");
        CHECK_FALSE(s.table().rows[0]->cells[1]->propsChange);
        CHECK(s.table().props->alignment == Alignment::Center);
        CHECK(s.table().rows[0]->props->repeatAsHeader == true);
    }
    SECTION("a change back leaves no record") {
        s.run(
            applyCellProps(s.editor.context(),
                           CellPropsPatch().clear(&CellProps::shading).clear(&CellProps::verticalAlignment)));
        s.run(applyRowProps(s.editor.context(), RowPropsPatch().clear(&RowProps::repeatAsHeader)));
        s.run(applyTableProps(s.editor.context(), TablePropsPatch().clear(&TableProps::alignment)));
        CHECK(s.editor.document() == start);
    }
}

TEST_CASE("a new width of a table alone leaves no record, since rejecting would keep it") {
    Session s(u"@a b", u"Ann");
    const TableWidth half{WidthKind::Percent, 2500};
    s.run(applyTableProps(s.editor.context(), TablePropsPatch().set(&TableProps::width, half)));
    CHECK(s.table().props->width == half);
    CHECK_FALSE(s.table().propsChange);

    // Nor does it make the record of somebody else mine.
    s.run(applyTableProps(s.editor.context(), centre()));
    s.editor.setAuthor(u"Bo");
    s.run(applyTableProps(s.editor.context(), TablePropsPatch().clear(&TableProps::width)));
    REQUIRE(s.table().propsChange);
    CHECK(s.table().propsChange->info->author == u"Ann");
}

TEST_CASE("setting column widths takes the widths of cells and of the table along") {
    tables::Case start = tables::withWidths(tables::parse(u". a- @b / c d- e / f g h i"),
                                            {fromPoints(10), fromPoints(20), fromPoints(30), fromPoints(40)});
    Table wide = get<Table>(body(start.document), 1);
    wide.props = ref(only(&TableProps::width, TableWidth{WidthKind::Length, fromPoints(100)}));
    start.document = withBody(start.document, body(start.document).replace(1, ref(wide)));
    for (const std::u16string_view author : {u"", u"Ann"}) {
        Session s(start, author);
        const std::vector<Emu> widths{fromPoints(40), fromPoints(20), fromPoints(35), fromPoints(25)};
        const Transaction transaction = setColumnWidths(s.editor.context(), widths).value();
        CHECK(transaction.steps.size() == 2); // the table, and its rows
        REQUIRE(s.editor.run(transaction).ok());
        CHECK(s.table().grid == widths);
        CHECK(s.table().props->width == TableWidth{WidthKind::Length, fromPoints(120)});
        CHECK(s.table().props->fixedLayout == true);
        CHECK(tables::areWidthsOfGrid({s.editor.document(), {}}));
        CHECK(validate(s.editor.document()).empty());
        CHECK_FALSE(s.table().propsChange);
        CHECK(s.editor.selection() == start.selection);
        REQUIRE(s.editor.undo());
        CHECK(s.editor.document() == start.document);
    }
}

TEST_CASE("setting column widths refuses what does not fit the table") {
    Session s(u"a @b");
    const auto isRefused = [&s](const std::vector<Emu>& widths) {
        const Result<Transaction> result = setColumnWidths(s.editor.context(), widths);
        return !result.ok() && result.error().code == ErrorCode::InvalidArgument;
    };
    CHECK(isRefused({1}));
    CHECK(isRefused({1, 1, 1}));
    CHECK(isRefused({1, 0}));
    CHECK(isRefused({-1, 1}));
    CHECK(isRefused({std::numeric_limits<Emu>::max(), std::numeric_limits<Emu>::max()}));
    CHECK_FALSE(isRefused({1, 1}));
    Session outside(u"a b");
    CHECK(setColumnWidths(outside.editor.context(), {}).value().steps.empty());
}

// "t2" for a double line above, and so on; "." for none, "?" if they differ or there is no such line.
std::string bordersIn(Session& s) {
    const AreaBorders now = bordersOf(s.editor.context());
    std::string result;
    for (const auto& each : {now.top, now.bottom, now.start, now.end, now.insideH, now.insideV})
        result += !each                                ? "?"
                  : each->style == BorderStyle::None   ? "."
                  : each->style == BorderStyle::Single ? "1"
                                                       : "2";
    return result;
}

TEST_CASE("borders go around the touched cells, or between them") {
    const Border two{BorderStyle::Double, 8, 0, {}};
    Session s(u"a [b c / d ]e f / g h i"); // only the first two of b c / d e
    s.run(applyTableProps(s.editor.context(),
                          TablePropsPatch()
                              .set(&TableProps::borderTop, Border{BorderStyle::Single, 4, 0, {}})
                              .set(&TableProps::borderInsideH, Border{BorderStyle::Single, 4, 0, {}})));
    CHECK(bordersIn(s) == "11..1?"); // one column has no line between columns
    AreaBorders change;
    change.top = change.start = two;
    change.insideH = Border();
    s.run(applyBorders(s.editor.context(), change));
    CHECK(bordersIn(s) == "212..?");
    const auto lineOf = [&s](std::size_t row, std::size_t cell, std::optional<Border> CellProps::* side) {
        return s.table().rows[row]->cells[cell]->props.get()->*side;
    };
    CHECK(lineOf(0, 0, &CellProps::borderEnd) == two); // the cell beside says the same
    CHECK(lineOf(1, 1, &CellProps::borderTop) == Border());
    CHECK_FALSE(lineOf(0, 1, &CellProps::borderEnd));
    CHECK_FALSE(lineOf(1, 1, &CellProps::borderBottom));
    s.run(applyBorders(s.editor.context(), change)); // once more changes nothing

    REQUIRE(s.editor.setSelection({s.editor.selection().head, s.editor.selection().head}).ok());
    CHECK(bordersIn(s) == ".12.??"); // the one above is that of the other cell
}

TEST_CASE("no border runs through merged cells") {
    Session s(u"[_a b / ^c ]d");
    CHECK(bordersIn(s) == "......");
    AreaBorders change;
    change.insideH = Border{BorderStyle::Double, 8, 0, {}};
    s.run(applyBorders(s.editor.context(), change));
    CHECK(s.cells([](const Cell& cell) { return cell.props->borderTop || cell.props->borderBottom; }) ==
          "-x/-x");
}

TEST_CASE("new borders are recorded as formatting") {
    Session s(u"[a ]b", u"Ann");
    AreaBorders change;
    change.insideV = Border{BorderStyle::Double, 8, 0, {}};
    const Document before = s.editor.document();
    s.run(applyBorders(s.editor.context(), change));
    CHECK(s.cells([](const Cell& cell) { return cell.propsChange != nullptr; }) == "xx");
    s.resolve(Resolution::Reject);
    CHECK(s.editor.document() == before);
}

TEST_CASE("a column needs room for the padding of its cells, and for some text") {
    Session s(u"a b c / d- e");
    CellProps padded;
    padded.marginStart = fromPoints(7);
    padded.marginEnd = fromPoints(9);
    tables::Case start = tables::parse(u"@a b c / d- e");
    start = tables::withTable(start, [&](Table& table) {
        tables::changeRow(table, 0, [&](Row& line) {
            Cell cell = *line.cells[1];
            cell.props = ref(padded);
            line.cells[1] = ref(std::move(cell));
        });
        TableProps props = *table.props;
        props.marginStart = props.marginEnd = fromPoints(3);
        table.props = ref(std::move(props));
    });
    const std::vector<Emu> least = leastColumnWidths(start.document, tables::tableOf(start.document));
    CHECK(least == std::vector<Emu>{fromPoints(11), fromPoints(21), fromPoints(11)});
}

TEST_CASE("the look of a table selection has what all its rows and cells share") {
    Session s(u"a [b / c ]d");
    s.run(applyTableProps(s.editor.context(), centre()));
    s.run(applyCellProps(s.editor.context(), shade()));
    REQUIRE(s.editor.setSelection({s.editor.selection().head, s.editor.selection().head}).ok());
    s.run(applyRowProps(s.editor.context(), header()));
    TableAreaLook look = tableLookOf(s.editor.context()).value_or(TableAreaLook{});
    CHECK(look.table.alignment == Alignment::Center);
    CHECK(look.row.repeatAsHeader == true);
    CHECK(look.cell.shading == grey);
    CHECK(look.cell.verticalAlignment == VerticalAlignment::Top);
    CHECK(look.columns == s.table().grid);

    s.run(applyCellProps(s.editor.context(), CellPropsPatch().clear(&CellProps::shading)));
    const Position first{blockId(s.table().rows[0]->cells[0]->children.front()), 0};
    REQUIRE(s.editor.setSelection({first, s.editor.selection().head}).ok());
    look = tableLookOf(s.editor.context()).value_or(TableAreaLook{});
    CHECK_FALSE(look.cell.shading);
    CHECK_FALSE(look.row.repeatAsHeader);
    CHECK(look.cell.verticalAlignment == VerticalAlignment::Top);
}

} // namespace de::test::table_format
