#include "core/commands/slice.h"
#include "core/commands/tables.h"
#include "support/commands.h"
#include "support/slices.h"
#include "support/table_notation.h"
#include "support/tracked_commands.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Cells pasted over a table fill its cells one by one (SPEC 5.5). support/notation.h and
// support/table_notation.h explain how the tables are written.
namespace de::test::paste_cells {

namespace {

// Four cells, from corner to corner.
constexpr std::u16string_view four = u"T({[x}|{y} / {z}|{]w}) {}";

// What a paste over a table with merged cells gives, or why it is refused.
std::string pasted(std::u16string_view source, std::u16string_view target) {
    const tables::Case from = tables::parse(source), to = tables::parse(target);
    Editor editor(to.document);
    REQUIRE(editor.setSelection(to.selection).ok());
    const Result<Transaction> made = pasteSlice(editor.context(), copySlice(from.document, from.selection));
    if (!made.ok()) {
        CHECK(editor.document() == to.document);
        return made.error().message;
    }
    REQUIRE(editor.run(made.value()).ok());
    const std::string result = tables::print(editor.document(), editor.selection());
    REQUIRE(editor.undo());
    CHECK(editor.document() == to.document);
    return result;
}

constexpr const char* doesNotFit = "the copied cells and the cells here are merged in different ways";

} // namespace

TEST_CASE("pasted cells fill the cells from the caret on") {
    check(u"{o} T({a^}|{b} / {c}|{d}) {p}", paste(u"T({[x}|{]y}) {}"), u"{o} T({x}|{y^} / {c}|{d}) {p}");
    check(u"T({a}|{b} / {c}|{^d}) {}", paste(u"T({[x}|{]y}) {}"), u"T({a}|{b}|{} / {c}|{x}|{y^}) {}");
}

TEST_CASE("pasted cells fill the cells from the first selected one on") {
    for (const std::u16string_view start : {u"T({a}|{b}|{c} / {d}|{e[}|{f} / {g}|{h}|{i]}) {}",
                                            u"T({a}|{b}|{c} / {d}|{e}|{f]} / {g}|{h[}|{i}) {}"})
        check(start, paste(four), u"T({a}|{b}|{c} / {d}|{x}|{y} / {g}|{z}|{w^}) {}");
    // What was selected beyond them stays.
    check(u"T({a[}|{b}|{c} / {d}|{e}|{f]}) {}", paste(u"T({[x}|{]y}) {}"),
          u"T({x}|{y^}|{c} / {d}|{e}|{f}) {}");
}

TEST_CASE("cells beyond the last row or column of a table are added") {
    check(u"T({a}|{b} / {c}|{d^}) {}", paste(four), u"T({a}|{b}|{} / {c}|{x}|{y} / {}|{z}|{w^}) {}");
    check(u"T({^}) {}", paste(u"T({[x} / {y} / {]z}) {}"), u"T({x} / {y} / {z^}) {}");
}

TEST_CASE("pasted cells go into the innermost table") {
    check(u"T({a}|T({^}|{c} / {d}|{e}) {f}) {}", paste(four), u"T({a}|T({x}|{y} / {z}|{w^}) {f}) {}");
    check(u"T({a}|T({[b}|{c}) {f]}) {}", paste(u"T({[x}|{]y}) {}"), u"T({a}|{x}|{y^}) {}");
}

TEST_CASE("all that is in a cell takes the place of all that was in another") {
    checkPaste(u"T(c{[x} H{*y*}|T({t}) {]}) {}", u"T({a} H{b^}|{c}) {}", u"T(c{x} H{*y*}|T({t}) {^}) {}");
    check(u"T({a^}|{b}) {}", paste(u"T({[}|{]y}) {}"), u"T({}|{y^}) {}");
    check(u"T({a^}|{b}) {}", paste(copied(u"T({[x<1=1r>1}|{]y}) {}"), Origin::Same),
          u"T({x<1=1r>1}|{y^}) {}");
}

TEST_CASE("pasted cells are tracked") {
    checkTracked(u"{o} T({a^}|{b} / {c}|{d}) {p}", paste(u"T({[x}|{]y}) {}"),
                 u"{o} T({-a-+x+}|{-b-+y+^} / {c}|{d}) {p}");
    checkTracked(u"T({a} {b^}|{}) {}", paste(u"T({[x} {y}|{]z}) {}"), u"T({-a-}- {-b-+x+}+ {+y+}|{+z+^}) {}");
    checkTracked(u"T({a}|{b^}) {}", paste(u"T({[x} / {]y}) {}"), u"T({a}|{-b-+x+} / +{}+|{+y+^}+) {}");
    checkTracked(u"T({a^} / {b}) {}", paste(u"T({[x}|{]y}) {}"), u"T({-a-+x+}|:+{+y+^} / {b}|:+{}) {}");
}

TEST_CASE("merged cells take cells that are merged in the same way") {
    CHECK(pasted(u"[a- / b ]c", u"@k- l / m n o") == "a- l / b @c o");
    CHECK(pasted(u"_[a b / ^c ]d", u"_@k l / ^m n") == "_a b / ^m @d");
    CHECK(pasted(u"[a ]b", u"_@k l / ^m n") == "_a @b / ^m n"); // what is beside it stays
    CHECK(pasted(u"[a ]b", u"@k- l") == doesNotFit);
    CHECK(pasted(u"[a- / b ]c", u"@k l / m n") == doesNotFit);
    CHECK(pasted(u"[a / b / ]c", u"k _l / @m ^n / o p") == "k _l / a ^n / b p / @c *");
    CHECK(pasted(u"[a ]b", u"k _l / @m ^n") == doesNotFit);
    CHECK(pasted(u"[a / ]b", u". @k / l m") == ". a / l @b");
    CHECK(pasted(u"[a ]b / c d", u"@k .") == doesNotFit);
    CHECK(pasted(u"[a / b / ]c", u"@k- l / m- n") == doesNotFit);
}

TEST_CASE("empty cells over empty cells change nothing") {
    const tables::Case empty = tables::parse(u"[* / ]*");
    Editor editor(empty.document);
    REQUIRE(editor.setSelection(empty.selection).ok());
    const Result<Transaction> made = pasteSlice(editor.context(), copySlice(empty.document, empty.selection));
    REQUIRE(made.ok());
    CHECK(made.value().steps.empty());
}

TEST_CASE("cells are pasted within the limits") {
    const auto resultOf = [](std::size_t columns, const Table& source) {
        std::vector<Block> list;
        Table wide;
        Row row;
        std::uint64_t id = 1;
        wide.id = {id++};
        row.id = {id++};
        for (std::size_t i = 0; i < columns; ++i) {
            wide.grid.push_back(fromPoints(1));
            Cell each = cell(p());
            each.id = {id++};
            Paragraph inside = p();
            inside.id = {id++};
            each.children = blocks(inside);
            row.cells.push_back(ref(each));
        }
        const Position last{{id - 1}, 0};
        wide.rows = {ref(row)};
        Paragraph behind = p();
        behind.id = {id};
        Editor editor(doc(wide, behind));
        REQUIRE(editor.setSelection({last, last}).ok());
        Slice slice;
        slice.content = doc(source);
        const Result<Transaction> made = pasteSlice(editor.context(), slice);
        return made.ok() ? editor.run(made.value()).ok() ? std::string("done") : "invalid"
                         : made.error().message;
    };
    const Table two = table(row(cell(p(u"x")), cell(p(u"y"))));
    CHECK(resultOf(1023, two) == "done");
    CHECK(resultOf(1024, two) == "table columns: at most 1024");
    Table high = two;
    high.rows.assign(102, ref(row(cell(p(u"x")), cell(p(u"y")))));
    CHECK(resultOf(1000, high) == "the table would get too many new cells");
}

} // namespace de::test::paste_cells
