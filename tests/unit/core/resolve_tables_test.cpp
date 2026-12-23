#include "core/commands/slice.h"
#include "support/resolve.h"
#include "support/table_notation.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Accepting and rejecting tracked changes of tables (SPEC 6.5, steps 1 and 3), in the notation of
// support/table_notation.h: + & cells that Ann or Bo inserted, ~ % deleted, +: the same for a row.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::resolving_tables {

namespace {

RevisionFilter ann() { return by(u"Ann"); }
RevisionFilter bo() { return by(u"Bo"); }

// Each command is one undo step.
tables::Case run(const tables::Case& start, const std::vector<Command>& commands) {
    REQUIRE(validate(start.document).empty());
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    for (const Command& command : commands) {
        const Transaction transaction = command(editor.context());
        CHECK(obeysRule1(editor.document(), transaction.steps));
        REQUIRE(editor.run(transaction).ok());
        CHECK(validate(editor.document()).empty());
    }
    tables::Case result{editor.document(), editor.selection()};
    while (editor.undo()) {
    }
    CHECK(editor.document() == start.document);
    while (editor.redo()) {
    }
    CHECK(editor.document() == result.document);
    return result;
}

void checkTable(std::u16string_view before, const std::vector<Command>& commands, const std::string& after) {
    const tables::Case start = tables::parse(before);
    INFO("before: " << tables::print(start.document, start.selection));
    const tables::Case result = run(start, commands);
    CHECK(tables::print(result.document, result.selection) == after);
}
void checkBoth(std::u16string_view before, const std::string& accepted, const std::string& rejected) {
    checkTable(before, {accept()}, accepted);
    checkTable(before, {reject()}, rejected);
}

} // namespace

// --- Rows

TEST_CASE("rows go or stay, and a table without rows goes") {
    checkBoth(u"@a b / ~: c d", "@a b", "@a b / c d");
    checkBoth(u"@a b / +: c d", "@a b / c d", "@a b");
    checkBoth(u"+%: @a / b", "b", "b");
    checkTable(u"@a / +%: b", {accept(ann())}, "@a / %: b");
    checkTable(u"@a / +%: b", {reject(bo())}, "@a / +: b");
    checkBoth(u"~: a / ~: b", "@before / after", "a / b");
    checkBoth(u"@a / ()", "@a / ()", "@a / ()");
}

TEST_CASE("a row goes with all in it, whoever inserted that") {
    check(u"T({^a} / +{+b+&x&}+) {}", reject(ann()), u"T({^a}) {}");
    check(u"T({^a} / +{+b+&x&}+) {}", accept(ann()), u"T({^a} / {b&x&}) {}");
    check(u"T({^a} / -{-b-&x&}-) {}", accept(ann()), u"T({^a}) {}");
    check(u"T({^a} / +{+b+}+ / &T(&{&c&}&) {}&) {}", reject(), u"T({^a}) {}");
}

TEST_CASE("changes in the cells that stay are resolved as well") {
    checkTable(u"@a", {accept()}, "@a");
    check(u"T({^a-b-}- {c}|T(-{d}- / {e}) {f}+ {g}) {}", accept(), u"T({^ac}|T({e}) {f} {g}) {}");
    check(u"T({^a-b-}- {c}|T(-{d}- / {e}) {f}+ {g}) {}", reject(), u"T({^ab} {c}|T({d} / {e}) {fg}) {}");
    check(u"W(T(-{^a}- / {b}) {})", accept(), u"W(T({^b}) {})");
}

TEST_CASE("a merge goes on without the rows and cells that go") {
    checkBoth(u"@_a / ~: ^b / ^c", "@_a / ^c", "@_a / ^b / ^c");
    checkBoth(u"~: _a / ^b / @^c", "_b / @^c", "_a / ^b / @^c");
    checkTable(u"~_a / ^@b", {accept()}, "@_b"); // the row goes with its only cell
    checkTable(u"@x _a / y ~^b / z ^c", {accept()}, "@x _a / y- / z _c");
    checkTable(u"@_a ~b / ^c d", {accept()}, "@_a- / _c d");
    checkTable(u"@x ~_a / y ^b", {accept()}, "@x- / y _b");
    // Not into the neighbour that gets the place of the merged cell above, which would hide the text.
    checkTable(u"~_a @x / ^b ~y / c d", {accept()}, "@x- / _b- / c d");
    checkTable(u"+_a @x / ^b +y / c d", {reject()}, "@x- / _b- / c d");
    checkTable(u"_a @x / ~^b y / ^c ~z / d e", {accept()}, "_a @x / y- / _c- / d e");
    checkTable(u"~_a @x / ^b ~y / ^c ~z / d e", {accept()}, "@x- / _b- / ^c- / d e");
}

// --- Cells and columns

TEST_CASE("a removed cell whose columns stay gives its width to a neighbour") {
    checkBoth(u"@a ~b / c d", "@a- / c d", "@a b / c d");
    checkBoth(u"@a +b / c d", "@a b / c d", "@a- / c d");
    checkTable(u"~a @b / c d", {accept()}, "@b- / c d");
    checkTable(u"~a ~b @c / d e f", {accept()}, "@c-- / d e f");
    checkTable(u"@a ~b ~c / d e f", {accept()}, "@a-- / d e f");
    checkTable(u". @a ~b . / c d e f", {accept()}, ". @a- . / c d e f");
}

TEST_CASE("the columns of removed cells go, and wider cells get narrower") {
    checkBoth(u"@a ~b / c ~d", "@a / c", "@a b / c d");
    checkBoth(u"@a +b / c +d", "@a b / c d", "@a / c");
    checkBoth(u"@a ~b c / d- e", "@a c / d e", "@a b c / d- e");
    checkBoth(u"@a +b c / d-- ", "@a b c / d--", "@a c / d-");
    checkTable(u"@a ~b c / . . d", {accept()}, "@a c / . d");
    checkTable(u"@a ~b / c .", {accept()}, "@a / c");
    checkTable(u"~a @b / ~c", {accept()}, "@b");
    checkTable(u"@a ~b- c / d e f g", {accept()}, "@a-- c / d e f g");
    checkTable(u"@a ~b- c / d ~e f g", {accept()}, "@a- c / d f g"); // one of its columns goes, one stays
}

TEST_CASE("marks on cells in rows that go count for the columns too") {
    checkTable(u"~: ~a b / @c-", {accept()}, "@c");
    checkTable(u"~: ~a b / @c d", {accept()}, "@c d");
    checkTable(u"%: ~a b / @c-", {accept(ann())}, "%: b / @c");
}

TEST_CASE("a cell that two deletions marked keeps its text while one of them is not accepted") {
    // Ann deletes column 1, then Bo column 2, so d goes only with both.
    constexpr std::u16string_view both = u"~a %b @c / %d- e";
    checkBoth(both, "@c / e", "a b @c / d- e");
    checkTable(both, {reject(ann()), accept(bo())}, "a @c / d e");
    checkTable(both, {accept(bo()), reject(ann())}, "a @c / d e");
    checkTable(both, {reject(bo()), accept(ann())}, "b @c / d e");
    checkTable(both, {accept(ann()), reject(bo())}, "b @c / d e");
    checkTable(both, {accept(ann()), accept(bo())}, "@c / e");
    checkTable(both, {accept(bo()), accept(ann())}, "@c / e");
    checkTable(both, {reject(ann())}, "a %b @c / d- e");
    checkTable(both, {accept(ann())}, "%b @c / %d e");
    checkTable(u"%a ~b @c / %d- e", {reject(ann())}, "%a b @c / d- e"); // whichever side it reaches out of
    // A column that is open in one row and accepted in another is no reason to keep a cell.
    checkTable(u"~a x / %b y / %c- / d @e", {accept(bo())}, "~a x / y- / d @e");
    // What is left of it goes with the deletion that is still open, which is Ann's.
    checkTable(both, {accept(bo())}, "~a @c / ~d e");
    checkTable(u"%: ~a %b / @x- / %d-", {accept(bo())}, "@x / ~d");
    // Several such cells, of which none may speak for the other.
    checkTable(u"~a %b @c / %d- e / %f- g", {accept(bo())}, "~a @c / ~d e / ~f g");
    checkTable(u"~a %b %c @d / %e- %f g / %h-- i", {accept(bo())}, "~a @d / ~e g / ~h i");
    checkTable(u"~a %b %c @d / %e- %f g / %h-- i", {reject(ann())}, "a %b %c @d / e- %f g / h-- i");
}

TEST_CASE("a wide cell that only an open deletion holds has nothing to accept") {
    tables::Case start = tables::parse(u"~@a- / ~b ~c / d e");
    const BlockId wide = start.selection.head.block;
    start.selection = {{wide, 0}, {wide, 1}};
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    CHECK(selected(Resolution::Accept)(editor.context()).steps.empty());
}

TEST_CASE("rejecting an inserted column gives the others their widths back") {
    const std::vector<Emu> grid{fromPoints(100), fromPoints(50), fromPoints(150)};
    const tables::Case start = tables::withWidths(tables::parse(u"@a +b c / d +e f / g--"), grid);
    const tables::Case back = run(start, {reject()});
    CHECK(tables::print(back.document, back.selection) == "@a c / d f / g-");
    CHECK(tables::tableOf(back.document).grid == std::vector<Emu>{fromPoints(120), fromPoints(180)});
    CHECK(tables::areWidthsOfGrid(back));
}

TEST_CASE("without an accepted column the table is narrower, and a cell that got wider says so") {
    const std::vector<Emu> grid{fromPoints(100), fromPoints(50), fromPoints(150)};
    const tables::Case narrower =
        run(tables::withWidths(tables::parse(u"@a ~b c / d ~e f"), grid), {accept()});
    CHECK(tables::tableOf(narrower.document).grid == std::vector<Emu>{fromPoints(100), fromPoints(150)});
    CHECK(tables::areWidthsOfGrid(narrower));
    const tables::Case wider = run(tables::withWidths(tables::parse(u"@a ~b c / d e f"), grid), {accept()});
    CHECK(tables::print(wider.document, wider.selection) == "@a- c / d e f");
    CHECK(tables::areWidthsOfGrid(wider));
}

TEST_CASE("a cell gets no width added that is of another kind") {
    const tables::Case start = tables::withTable(tables::parse(u"@a ~b / c d"), [](Table& table) {
        tables::changeRow(table, 0, [](Row& row) {
            Cell first = *row.cells[0];
            CellProps props = *first.props;
            props.width = TableWidth{WidthKind::Length, 100};
            first.props = ref(props);
            row.cells[0] = ref(first);
            Cell second = *row.cells[1];
            props.width = TableWidth{WidthKind::Percent, 1000};
            second.props = ref(props);
            row.cells[1] = ref(second);
        });
    });
    const tables::Case result = run(start, {accept()});
    CHECK(tables::tableOf(result.document).rows[0]->cells[0]->props->width ==
          TableWidth{WidthKind::Length, 100});
}

// --- Property changes

TEST_CASE("rejecting a property change of a table keeps its structure and widths") {
    const auto info = ref(RevisionInfo{u"Ann", "2026"});
    const std::vector<Emu> grid{fromPoints(100), fromPoints(50)};
    const auto colour = [](std::uint8_t percent) {
        Shading result;
        result.percent = percent;
        return result;
    };
    // The cells were not merged when their colour changed, and the rows had no empty columns.
    const tables::Case start =
        tables::withTable(tables::withWidths(tables::parse(u"@_a . / ^b . / . c"), grid), [&](Table& table) {
            TableProps old;
            old.alignment = Alignment::Center;
            old.width = TableWidth{WidthKind::Length, 1};
            table.propsChange = ref(PropsChange<TableProps>{info, ref(old)});
            for (std::size_t i = 0; i < 3; ++i)
                tables::changeRow(table, i, [&](Row& row) {
                    RowProps before;
                    before.cantSplit = true;
                    before.gridBefore = 1;
                    before.widthBefore = TableWidth{WidthKind::Length, 7};
                    row.propsChange = ref(PropsChange<RowProps>{info, ref(before)});
                    Cell cell = *row.cells[0];
                    CellProps look;
                    look.shading = colour(1);
                    look.width = TableWidth{WidthKind::Length, 5};
                    look.gridSpan = 7;
                    look.verticalMerge = i == 0 ? VerticalMerge::Continue : VerticalMerge::Start;
                    cell.propsChange = ref(PropsChange<CellProps>{info, ref(look)});
                    CellProps now = *cell.props;
                    now.shading = colour(2);
                    cell.props = ref(now);
                    row.cells[0] = ref(cell);
                });
        });
    for (const Resolution resolution : {Resolution::Accept, Resolution::Reject}) {
        const bool isReject = resolution == Resolution::Reject;
        const tables::Case result = run(start, {isReject ? reject() : accept()});
        CHECK(tables::print(result.document, result.selection) == "@_a . / ^b . / . c");
        CHECK(tables::areWidthsOfGrid(result));
        const Table& table = tables::tableOf(result.document);
        CHECK_FALSE(table.propsChange);
        CHECK((table.props->alignment == Alignment::Center) == isReject);
        for (const Ref<Row>& row : table.rows) {
            CHECK_FALSE(row->propsChange);
            CHECK((row->props->cantSplit == true) == isReject);
            CHECK_FALSE(row->cells[0]->propsChange);
            CHECK(row->cells[0]->props->shading == colour(isReject ? 1 : 2));
        }
    }
}

// --- Slices

TEST_CASE("copying follows the same rules for columns as accepting") {
    for (const std::u16string_view text :
         {u"a ~b / c ~d", u"a ~b / c d", u"~a b / c-", u"x _a / y ~^b / z ^c", u"~: ~a b / c-"}) {
        const Document document = tables::parse(text).document;
        const Slice slice = copySlice(document, {{{1}, 0}, {{3}, 5}});
        const tables::Case wanted = run({document, {{{1}, 0}, {{1}, 0}}}, {accept()});
        CHECK(slice.content.stories->body()->blocks == body(wanted.document));
    }
}

} // namespace de::test::resolving_tables
