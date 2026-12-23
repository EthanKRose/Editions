#include "core/commands/tables.h"
#include "core/commands/text.h"
#include "support/commands.h"
#include "support/revision_model.h"
#include "support/slices.h"
#include "support/table_notation.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Table commands with tracking on (SPEC 6.4), row by row, in the notations of support/notation.h and
// support/table_notation.h.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::revision_tables {

namespace {

Transaction above(const EditContext& context) { return insertRows(context, RowSide::Above); }
Transaction below(const EditContext& context) { return insertRows(context, RowSide::Below); }
Transaction noRows(const EditContext& context) { return deleteRows(context); }
Transaction left(const EditContext& context) { return insertColumns(context, ColumnSide::Left).value(); }
Transaction right(const EditContext& context) { return insertColumns(context, ColumnSide::Right).value(); }
Transaction noColumns(const EditContext& context) { return deleteColumns(context); }
Transaction newTable(const EditContext& context) { return insertTable(context, 1, 1).value(); }
Transaction forward(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeAfter);
}
Transaction backspace(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeBefore);
}
Transaction type(const EditContext& context) { return insertText(context, u"x"); }

void checkAnn(std::u16string_view before, const Command& command, std::u16string_view after) {
    check(before, command, after, StoryKind::Body, u"Ann");
}
void checkBo(std::u16string_view before, const Command& command, std::u16string_view after) {
    check(before, command, after, StoryKind::Body, u"Bo");
}

tables::Case run(const tables::Case& start, const std::vector<Command>& commands,
                 std::u16string_view author) {
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    editor.setTracking(!author.empty());
    editor.setAuthor(author);
    for (const Command& command : commands) {
        const Transaction transaction = command(editor.context());
        CHECK(obeysRule1(editor.document(), transaction.steps));
        REQUIRE(editor.run(transaction).ok());
        REQUIRE(validate(editor.document()).empty());
    }
    tables::Case result{editor.document(), editor.selection()};
    while (editor.undo()) {
    }
    CHECK(editor.document() == start.document);
    return result;
}

// In the notation for merged cells. Without marks before, it also checks both laws of SPEC 6.5.
void checkTable(std::u16string_view before, const Command& command, const std::string& after,
                std::u16string_view author = u"Ann") {
    const tables::Case start = tables::parse(before);
    INFO("before: " << tables::print(start.document, start.selection));
    const tables::Case result = run(start, {command}, author);
    CHECK(tables::print(result.document, result.selection) == after);
    if (before.find_first_of(u"+&~%") != std::u16string_view::npos)
        return;
    using namespace revision_model;
    const auto bare = [&start](const Document& document) { return comparable(document, start.document); };
    CHECK(equalIgnoringBlockIds(bare(rejected(result.document)), bare(start.document)));
    CHECK(equalIgnoringBlockIds(bare(accepted(result.document)), bare(run(start, {command}, {}).document)));
}

// Both laws of SPEC 6.5 for some commands of Ann's.
void checkLaws(std::u16string_view before, const std::vector<Command>& commands) {
    const Marked marked = parse(before);
    const tables::Case start{marked.document, marked.selection};
    INFO("before:  " << print(marked));
    const tables::Case tracked = run(start, commands, u"Ann");
    const tables::Case plain = run(start, commands, {});
    INFO("tracked: " << print(tracked.document, tracked.selection));
    INFO("wanted:  " << print(plain.document, plain.selection));
    using namespace revision_model;
    const auto bare = [&start](const Document& document) { return comparable(document, start.document); };
    const Document back = bare(rejected(tracked.document));
    INFO("rejected: " << print(back, {}));
    CHECK(equalIgnoringBlockIds(back, bare(start.document)));
    const Document on = bare(accepted(tracked.document));
    INFO("accepted: " << print(on, {}));
    CHECK(equalIgnoringBlockIds(on, bare(plain.document)));
}

} // namespace

// --- Rows

TEST_CASE("tracked: new rows are inserted by me, with their contents") {
    checkAnn(u"T({a^}|{b}) {}", below, u"T({a}|{b} / +{^}+|{}+) {}");
    checkAnn(u"T({a^}|{b}) {}", above, u"T(+{^}+|{}+ / {a}|{b}) {}");
    checkBo(u"T({a^}) {}", below, u"T({a} / &{^}&) {}");
    checkAnn(u"T({[a} / {b]}) {}", below, u"T({a} / {b} / +{^}+ / +{}+) {}");
    checkAnn(u"T(&{a^}) {}", below, u"T(&{a} / +{^}+) {}");
    checkAnn(u"T(-{-a^-}-) {}", below, u"T(-{-a-}- / +{^}+) {}");
    checkTable(u"_a b / ^@c d", below, "_a b / ^c d / +: @* *");
    checkTable(u"_@a b / ^c d", above, "+: @* * / _a b / ^c d");
    checkTable(u"_a @b / ^c d", below, "_a b / +: ^* @* / ^c d"); // the merge goes on
}

TEST_CASE("tracked: a new row belongs to the inserted or deleted columns that it crosses") {
    checkAnn(u"T({a}|:-{b^}) {}", below, u"T({a}|:-{b} / +{}+|:-{^}+) {}");
    checkAnn(u"T({a^}|:&{b}) {}", below, u"T({a}|:&{b} / +{^}+|:&{}+) {}");
    checkLaws(u"T({a}|{b^}) {}", {noColumns, below});
    checkLaws(u"T({a}|{b^}) {}", {right, below});
    checkLaws(u"T({a}|{b^}) {}", {right, below, noColumns});
}

TEST_CASE("tracked: deleting rows marks them and their contents") {
    checkAnn(u"T({a^} / {b}) {}", noRows, u"T(-{^-a-}- / {b}) {}");
    checkAnn(u"T({a}|{b^} / {c}|{d}) {}", noRows, u"T(-{-a-}-|{^-b-}- / {c}|{d}) {}");
    checkAnn(u"T({[a} / {b]}) {}", noRows, u"T(-{^-a-}- / -{-b-}-) {}");
    checkAnn(u"T({a^}@ / {b}) {}", noRows, u"T(-{^-a-}@ / {b}) {}");
    checkAnn(u"T(T({x}|{y}) {a^} / {b}) {}", noRows, u"T(-T(-{-x-}-|{-y-}-) {^-a-}- / {b}) {}");
    checkAnn(u"T(-{-a^-}- / {b}) {}", noRows, u"T(-{^-a-}- / {b}) {}"); // no change
    checkBo(u"T(-{-a^-}- / {b}) {}", noRows, u"T(-{^-a-}- / {b}) {}");
    checkTable(u"@a b / _c d / ^e f", noRows, "~: @a b / _c d / ^e f");
    checkTable(u"_a @b / ^c d", noRows, "~: _a @b / ^c d");
}

TEST_CASE("tracked: rows that I inserted go for real") {
    checkAnn(u"T(+{a^} / {b}) {}", noRows, u"T({^b}) {}");
    checkAnn(u"T(+{&a&^} / {b}) {}", noRows, u"T({^b}) {}"); // also with text of others in them
    checkAnn(u"T({[a} / +{b} / {c]} / {d}) {}", noRows, u"T(-{^-a-}- / -{-c-}- / {d}) {}");
    checkBo(u"T(+{a^} / {b}) {}", noRows, u"T(+@{^@a@}@ / {b}) {}");
    checkAnn(u"{x} T(+{a^}) {y}", noRows, u"{x} {^y}");
    checkAnn(u"T(T(+{x} / {y}) {a^} / {b}) {}", noRows, u"T(-T(-{-y-}-) {^-a-}- / {b}) {}");
    checkTable(u"+: _a @b / ^c d", noRows, "_c @d"); // the next cell starts the merge
}

TEST_CASE("tracked: a field that loses a marker with a row is marked as a whole") {
    checkAnn(u"{<1} T({=1a^} / {b}) {c>1}", noRows, u"{-<1-} T(-{^-=1a-}- / {b}) {c->1-}");
    checkAnn(u"{<1} T(+{=1a^} / {b}) {c>1}", noRows, u"{} T({^b}) {c}"); // nothing of it can stay
    checkAnn(u"{+<1+} T({+=1+a^} / {b}) {c+>1+}", noRows, u"{} T(-{^-a-}- / {b}) {c}");
}

TEST_CASE("tracked: a row of mine that is inserted and deleted leaves nothing") {
    checkLaws(u"T({a^}|{b} / {c}|{d}) {}", {below, noRows});
    checkLaws(u"T({a^}|{b} / {c}|{d}) {}", {below, type, noRows, noRows});
    checkLaws(u"T({a}|{b} / {c^}|{d}) {}", {above, above, noRows});
}

// --- Columns

TEST_CASE("tracked: new columns have marks on their cells") {
    checkAnn(u"T({a^}|{b} / {c}|{d}) {}", right, u"T({a}|:+{^}|{b} / {c}|:+{}|{d}) {}");
    checkBo(u"T({a}|{b^}) {}", left, u"T({a}|:&{^}|{b}) {}");
    checkAnn(u"T({a}|:-{b^}) {}", right, u"T({a}|:-{b}|:+{^}) {}");
    checkTable(u"@a b / c-", right, "a @+* b / c--"); // one that only widens gets none
    checkTable(u"[a ]b- / c d e", left, "@+* +* +* a b- / +* +* +* c d e");
    checkTable(u"@a b / . c", left, "@+* a b / . . c");
    checkTable(u"a b @c / d", right, "a b c @+* / d");
}

TEST_CASE("tracked: deleting columns marks the cells that lie wholly in them") {
    checkAnn(u"T({a^}|{b} / {c}|{d}) {}", noColumns, u"T(:-{^a}|{b} / :-{c}|{d}) {}");
    checkBo(u"T(:+{a^}|{b}) {}", noColumns, u"T(:+@{^a}|{b}) {}");
    checkAnn(u"T(:@{a^}|{b}) {}", noColumns, u"T(:@{^a}|{b}) {}");
    checkTable(u"a @b c / d- e", noColumns, "a @~b c / d- e"); // the wider one is left alone
    checkTable(u"a @b- / c d e", noColumns, "a @~b- / c ~d ~e");
    checkTable(u"@a / b", noColumns, "@~a / ~b");
    checkTable(u"@a b / . c", noColumns, "@~a b / . c");
}

TEST_CASE("tracked: cells that I inserted go for real if nothing else is in their columns") {
    checkTable(u"a @+b c / d +e f", noColumns, "a @c / d f");
    checkTable(u"a @+b c / d--", noColumns, "a @c / d-");
    checkTable(u"a @+b c / d . .", noColumns, "a @c / d .");
    checkTable(u"a @+b c / +: d e f", noColumns, "a @c / +: d f"); // a row of mine is mine as well
    checkTable(u"a @+b c / d e f", noColumns, "a @+~b c / d ~e f");
    checkTable(u"a @+b c / &: d e f", noColumns, "a @+~b c / &: d ~e f");
    checkTable(u"a @+b c / d +e f", noColumns, "a @+%b c / d +%e f", u"Bo");
    checkTable(u"[a b +c ]d", noColumns, "@~a ~b ~d");
    checkTable(u"[+a b +c ]d e / +f g- +h i j", noColumns, "@~b ~d e / ~g +~h i j");
    checkTable(u"@+a / +b", noColumns, "before / @after");
    checkTable(u"+: @a b / +: c d", noColumns, "+: @b / +: d");
    checkTable(u"+: @a / +: b", noColumns, "before / @after");
}

TEST_CASE("tracked: a cell of mine with text or a field of others is marked instead") {
    checkAnn(u"T({a}|:+{+b^+}) {}", noColumns, u"T({^a}) {}");
    checkAnn(u"T({a}|:+{&b^&}) {}", noColumns, u"T({a}|:+-{^&b&}) {}");
    checkAnn(u"T({a}|:+{x^} / {b}|:+T({&y&}) {}) {}", noColumns, u"T({a}|:+-{^x} / {b}|:+-T({&y&}) {}) {}");
    checkAnn(u"{<1} T({a}|:+{+=1^+}) {>1}", noColumns, u"{-<1-} T({a}|:+-{^+-=1-+}) {->1-}");
}

TEST_CASE("tracked: a cell of mine with anything that somebody else inserted is marked instead") {
    checkAnn(u"T({a}|:+{^b}) {}", noColumns, u"T({^a}) {}"); // untracked text does not protect it
    checkAnn(u"T({a}|:+{^b}& {c}) {}", noColumns, u"T({a}|:+-{^b}& {c}) {}");
    checkAnn(u"T({a}|:+{^b} T(&{c}) {}) {}", noColumns, u"T({a}|:+-{^b} T(&{c}) {}) {}");
    checkAnn(u"T({a}|:+{^b} T({c}|:&{d}) {}) {}", noColumns, u"T({a}|:+-{^b} T({c}|:&{d}) {}) {}");
    // The cell itself, in rows of mine.
    checkTable(u"+: a @&b / +: c &d", noColumns, "+: a @&~b / +: c &~d");
    checkTable(u"+: a @+b / +: c &d", noColumns, "+: a @+~b / +: c &~d");
}

TEST_CASE("tracked: a cell in the columns of two deletions goes with the second one") {
    checkTable(u"~a @b c / d- e", noColumns, "~a @~b c / ~d- e");
    checkTable(u"a @b ~c / d e-", noColumns, "a @~b ~c / d ~e-");
    checkTable(u"&a @b c / d- e", noColumns, "&a @~b c / d- e");
    checkTable(u"~: ~a @b c / d- e", noColumns, "~: ~a @~b c / ~d- e"); // a mark in a deleted row counts
    checkTable(u"~a @b c / d- e / f g h", noColumns, "~a @~b c / d- e / f ~g h"); // f keeps the first one
    checkTable(u"~a @+b c / d- e", noColumns, "~a @c / ~d e"); // also if the second goes for real
    checkTable(u"~a @b c / d- e / ~: f g h", noColumns, "~a @~b c / ~d- e / ~: f ~g h"); // this f does not
    checkTable(u"~a @+b c / +d- e", noColumns, "~a @c / +~d e"); // which one of mine then does not
    checkTable(u"a @+b ~c / d +e-", noColumns, "a @~c / d +~e");
    checkTable(u"~a @b ~c d / e-- f", noColumns, "~a @~b ~c d / ~e-- f");
}

TEST_CASE("tracked: a field that loses a marker with a column is marked as a whole") {
    checkAnn(u"{<1} T({=1a^}|{b}) {c>1}", noColumns, u"{-<1-} T(:-{^-=1-a}|{b}) {c->1-}");
    checkAnn(u"T({<1a=1b>1^}|{b}) {c}", noColumns, u"T(:-{^<1a=1b>1}|{b}) {c}"); // all in the cell
}

TEST_CASE("tracked: deleting columns of mine gives the others their width back") {
    const auto widthsAfter = [](std::u16string_view text, const std::vector<Command>& commands) {
        const tables::Case start = tables::withWidths(tables::parse(text), {1000, 3000, 2000});
        const tables::Case result = run(start, commands, u"Ann");
        CHECK(tables::areWidthsOfGrid(result));
        return tables::tableOf(result.document).grid;
    };
    CHECK(widthsAfter(u"a @b c / d- e", {right, noColumns}) == std::vector<Emu>{1001, 2999, 2000}); // rounded
    CHECK(widthsAfter(u"a @b c / d- e", {noColumns}) == std::vector<Emu>{1000, 3000, 2000});
    // A table that is all mine is edited as without tracking.
    CHECK(widthsAfter(u"+: a @b c / +: d- e", {noColumns}) == std::vector<Emu>{1000, 2000});
}

TEST_CASE("tracked: inserting and deleting columns keeps both laws") {
    checkLaws(u"T({a^}|{b} / {c}|{d}) {}", {right, noColumns});
    checkLaws(u"T({a^}|{b} / {c}|{d}) {}", {right, type, noColumns, noColumns});
    checkLaws(u"T({a^}|{b} / {c}|{d}) {}", {left, right, noColumns});
    checkLaws(u"T({a^}|{b} / {c}|{d}) {}", {below, right, noRows, noColumns});
}

// --- New tables

TEST_CASE("tracked: a new table is inserted by me, with the paragraph end that it makes") {
    checkAnn(u"{^}", newTable, u"T(+{^}+) {}");
    checkBo(u"{^a}", newTable, u"T(&{^}&) {a}");
    checkAnn(u"{a^b}", newTable, u"{a}+ T(+{^}+) {b}");
    checkAnn(u"c{a^b}S", newTable, u"c{a}+ T(+{^}+) c{b}S");
    checkAnn(u"{a[b]c}", newTable, u"{a-b-}+ T(+{^}+) {c}");
    checkAnn(u"{a[b} {c]d}", newTable, u"{a-b-}- {-c-}+ T(+{^}+) {d}");
    checkAnn(u"F({[a} W({b]c})) {}", newTable,
             u"F({-a-}- W({-b-}+ T(+{^}+) {c})) {}");                         // starts with a paragraph
    checkAnn(u"{a[x} {(b]c)d}", newTable, u"{a-x-}- {}+ T(+{^}+) {(-b-c)d}"); // not inside the control
    checkAnn(u"{+[a]+b}", newTable, u"T(+{^}+) {b}");
    checkAnn(u"T({a^b}) {}", newTable, u"T({a}+ T(+{^}+) {b}) {}");
}

TEST_CASE("tracked: a paragraph end between deleted text and a new table goes either way") {
    checkAnn(u"{[a]b}", newTable, u"{-a-}+- T(+{^}+) {b}");
    checkAnn(u"{[a} {b]c}", newTable, u"{-a-}- {-b-}+- T(+{^}+) {c}");
    checkAnn(u"F({[a]b}) {}", newTable, u"F({-a-}+ T(+{^}+) {b}) {}"); // where one has to stay
    for (const std::u16string_view text :
         {u"{[a]b}", u"H{[a]b}", u"{[a} c{b]c}", u"{[a} c{b}S {]c}", u"F({[a]b}) {}", u"F(H{[a} c{]bc}) {}",
          u"{a[b} H{c]d}S", u"{a[} T({x}) {]b}", u"c{a[b} T({x}) H{c]d}", u"{[a} T({x}) {]}",
          u"{x} {[a} T({x}) c{b]c}", u"{a[b} T({c]d}) {}", u"{[b} T({c}|{d]e}) {}", u"T({x}) c{[a]}"})
        checkLaws(text, {newTable});
}

TEST_CASE("tracked: a paragraph stays between two tables, whatever is deleted") {
    checkAnn(u"T({a}) {^} T({b}) {}", newTable, u"T({a}) {}+ T(+{^}+) {} T({b}) {}");
    checkAnn(u"T({a}) {}- {^} T({b}) {}", newTable, u"T({a}) {}- {}+ T(+{^}+) {} T({b}) {}");
    checkAnn(u"T({a}) T(-{-x-}-) {^}", newTable, u"T({a}) T(-{-x-}-) {}+ T(+{^}+) {}");
    checkAnn(u"T({a}) T(:-{x}) {^}", newTable, u"T({a}) T(:-{x}) {}+ T(+{^}+) {}");
    checkAnn(u"{x} {^}@ T({b}) {}", newTable, u"{x} T(+{^}+) {}+ {}@ T({b}) {}");
    checkAnn(u"{x} {^}@ {y}", newTable, u"{x} T(+{^}+) {}@ {y}");
    checkAnn(u"T({a}) c{[x]}", newTable, u"T({a}) {-x-}+p T(+{^}+) c{}");
    // A table with all cells deleted is not there.
    checkAnn(u"T({a}) {^} T(:-{x}) T({b}) {}", forward, u"T({a}) {} T(:-{^x}) T({b}) {}");
    checkLaws(u"T({a}) {^} T({b}) {}", {newTable, noRows});
}

TEST_CASE("tracked: a paragraph end of mine before a new table joins once that is gone") {
    checkAnn(u"{-a-^}+ T(+{x}) {b}", forward, u"{-a-}+- T(+{^x}) {b}");
    checkAnn(u"{^}+ T(+{x}) {b}", forward, u"T(+{^x}) {b}");
    checkAnn(u"{[a}+ T(+{x}) {]b}", forward, u"{-a-^b}");
    checkAnn(u"{[a}+ T(&{x}) {]b}", forward, u"{-a-}+- T(&-{-x-}-) {^b}");
    checkAnn(u"{-a-}+- T(+{x^}) {b}", noRows, u"{-a-}+- {^b}");
    checkLaws(u"{a^b}", {newTable, backspace, backspace, backspace});
    checkLaws(u"{a^b}", {newTable, noRows});
}

TEST_CASE("tracked: an anchor never moves into an inserted table when a paragraph before it goes") {
    const Marked start = parse(u"{a} {^}+ T(+{b}+) {c}");
    const BlockList& blocks = body(start.document);
    const BlockId own = get<Paragraph>(blocks, 1).id;
    const Document document = withBookmark(start.document, 7, {own, 0}, {own, 0}, u"mark");
    Editor editor(document);
    REQUIRE(editor.setSelection(start.selection).ok());
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    REQUIRE(editor.run(deleteSelection(editor.context(), DeleteUnit::GraphemeAfter)).ok());
    CHECK(print(editor.document(), editor.selection()) == "{a} T(+{^b}+) {c}");
    CHECK(editor.document().anchors->anchors().front().start == Position{get<Paragraph>(blocks, 3).id, 0});
    REQUIRE(editor.undo());
    CHECK(editor.document() == document);
}

TEST_CASE("tracked: a cell goes with all of its columns or with none") {
    // The one in two columns stays for the text of somebody else in the second, and so does what is below it.
    checkTable(u"[+a- / +b ]c", noColumns, "@+~a- / +~b ~c");
    checkTable(u"[+a- +c / +d +e- / +f +g ]h", noColumns, "@+~a- +~c / +~d +~e- / +~f +~g ~h");
    // Of a field with a marker in a cell that goes, the others go too.
    checkAnn(u"T(:+{+[<1+}|{+>1]+}) {}", noColumns, u"T(:-{^}) {}");
}

TEST_CASE("tracked: what keeps blocks apart has no properties to return to") {
    checkAnn(u"T({a}) H{^b}", newTable, u"T({a}) {}+ T(+{^}+) H{b}");
    checkAnn(u"T(:-{a}) {^b}", newTable, u"T(:-{a}) T(+{^}+) {b}"); // which goes without its only column
    checkAnn(u"T() {^b}", newTable, u"T() {}+ T(+{^}+) {b}");       // but this one stays
    checkAnn(u"{a[b}+ T() {]c}", backspace, u"{a-^b-} T() {c}");
    // The end of a paragraph that has to stay before a table waits for that to go.
    checkAnn(u"F({[}+ T(&{&b&}&) {c]d}) {}", backspace, u"F({^}+- T(&-{&-b&-}&-) {-c-d}) {}");
}

TEST_CASE("a deletion without tracking leaves the caret in an inserted table") {
    const Marked start = parse(u"{a} {[} T(+{x]y}+) {b}");
    const tables::Case result = run({start.document, start.selection}, {backspace}, {});
    CHECK(print(result.document, result.selection) == "{a} T(+{^y}+) {b}");
}

TEST_CASE("tracked: my paragraph ends in rows of others join from the last to the first") {
    checkAnn(u"T({^a}|{x}+ {y}+ {z}) {}", noRows, u"T(-{^-a-}-|{-xyz-}-) {}");
    checkAnn(u"T({^a}|W({x}+ {y}+ {z}) {}) {}", noRows, u"T(-{^-a-}-|W({-xyz-}-) {}-) {}");
    checkAnn(u"T({^a}|{x}+ T({y}+ {z}) {}) {}", noRows, u"T(-{^-a-}-|{-x-} T(-{-yz-}-) {}-) {}");
    // Where the range ends, an end that is deleted already may have to stay for one before it.
    checkAnn(u"T(T({[a}) {y} {]}- T({v}) {}) {}", backspace, u"T(T({^-a-}-) {-y-} {}- T({v}) {}) {}");
    checkAnn(u"{[a} T({x}+ {y} {]z}- {w}) {}", backspace, u"{^-a-}- T({-xy-}- {z}- {w}) {}");
}

TEST_CASE("tracked: places in a table move with the text that goes for real around them") {
    // Each letter is one offset, and in both paragraphs one before the place goes.
    const Marked start = parse(u"{x} T({[a]}|{+b+cd}|{+e+fg}) {}");
    const BlockList& blocks = body(start.document);
    const auto idOf = [&](std::size_t cell) {
        return get<Paragraph>(get<Table>(blocks, 1).rows.front()->cells.at(cell)->children, 0).id;
    };
    const Document document = withBookmark(start.document, 7, {idOf(1), 2}, {idOf(2), 2}, u"mark");
    Editor editor(document);
    REQUIRE(editor.setSelection(start.selection).ok());
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    REQUIRE(editor.run(deleteRows(editor.context())).ok());
    CHECK(editor.document().anchors->anchors().front().start == Position{idOf(1), 1});
    CHECK(editor.document().anchors->anchors().front().end == Position{idOf(2), 1});
    REQUIRE(editor.undo());
    CHECK(editor.document() == document);
}

TEST_CASE("tracked: the caret moves with a field marker that goes before it") {
    checkAnn(u"{+<1+[b} T({x+>1+]yz}) {}", backspace, u"{^-b-}- T({-x-yz}) {}");
    checkAnn(u"T({a}|{+<1+[b}|{x+>1+]yz}) {}", backspace, u"T({a}|{^-b-}|{-xyz-}) {}"); // whole cells
}

TEST_CASE("the steps of deleting a column do not grow with the fields that it cuts") {
    // Each step copies the row list.
    for (const std::u16string_view sign : {u"", u"+"})
        for (const auto& [before, after] :
             {std::pair(u"", u" {}"), std::pair(u"W(", u" {}) {}"), std::pair(u"F({} ", u" {}) {}")}) {
            const auto steps = [&](char16_t rows, bool isTracking) {
                std::u16string text = std::u16string(before) + u"T({[a]}|{b}";
                for (char16_t pair = u'1'; pair < u'1' + rows; ++pair)
                    text.append(u" / {")
                        .append(sign)
                        .append({u'<', pair})
                        .append(sign)
                        .append(u"}|{c")
                        .append(sign)
                        .append({u'>', pair})
                        .append(sign)
                        .append(u"}");
                const Marked start = parse(text.append(u")").append(after));
                Editor editor(start.document);
                REQUIRE(editor.setSelection(start.selection).ok());
                editor.setTracking(isTracking);
                editor.setAuthor(u"Ann");
                const Transaction transaction = noColumns(editor.context());
                REQUIRE(editor.run(transaction).ok());
                REQUIRE(editor.undo());
                CHECK(editor.document() == start.document);
                return transaction.steps.size();
            };
            CHECK(steps(9, true) == steps(2, true));
            CHECK(steps(9, false) == steps(2, false));
        }
}

} // namespace de::test::revision_tables
