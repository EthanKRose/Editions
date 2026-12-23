#include "core/commands/revisions.h"
#include "core/commands/slice.h"
#include "core/commands/tables.h"
#include "core/commands/text.h"
#include "support/revision_model.h"
#include "support/slices.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Pasting with tracking on (SPEC 6.4), in the notation of support/notation.h.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::revision_paste {

namespace {

Transaction backspace(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeBefore);
}
Transaction forward(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeAfter);
}

void checkAnn(std::u16string_view before, const Command& command, std::u16string_view after) {
    check(before, command, after, StoryKind::Body, u"Ann");
}
void checkBo(std::u16string_view before, const Command& command, std::u16string_view after) {
    check(before, command, after, StoryKind::Body, u"Bo");
}
Command pasted(std::u16string_view source, const DropReport& dropped = {}) {
    return paste(copied(source), Origin::Same, dropped);
}

Marked run(const Marked& start, const std::vector<Command>& commands, bool isTracking) {
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    editor.setTracking(isTracking);
    editor.setAuthor(u"Ann");
    for (const Command& command : commands) {
        const Transaction transaction = command(editor.context());
        CHECK(obeysRule1(editor.document(), transaction.steps));
        REQUIRE(editor.run(transaction).ok());
    }
    Marked result{editor.document(), editor.selection()};
    while (editor.undo()) {
    }
    CHECK(editor.document() == start.document);
    return result;
}

// Both laws of SPEC 6.5 for some commands of Ann's.
void checkLaws(std::u16string_view before, const std::vector<Command>& commands) {
    const Marked start = parse(before);
    INFO("before:   " << print(start));
    const Marked tracked = run(start, commands, true);
    const Marked plain = run(start, commands, false);
    INFO("tracked:  " << print(tracked));
    INFO("wanted:   " << print(plain));
    using namespace revision_model;
    const Document back = comparable(rejected(tracked.document), start.document);
    INFO("rejected: " << print(back, {}));
    CHECK(equalIgnoringBlockIds(back, comparable(start.document, start.document)));
    const Document on = comparable(accepted(tracked.document), start.document);
    INFO("accepted: " << print(on, {}));
    CHECK(equalIgnoringBlockIds(on, comparable(plain.document, start.document)));
}

constexpr std::u16string_view open = u"{[x} Q{y]}";       // the text behind the caret goes on after y
constexpr std::u16string_view closed = u"H{[x} Q{y} {]}"; // here not
constexpr std::u16string_view withTable = u"{[x} T({y}|{z}) {]}";
constexpr std::u16string_view onlyTable = u"T({[y}) {]}";

} // namespace

TEST_CASE("tracked: pasted text is inserted by me, and its own changes are accepted") {
    checkAnn(u"{a^b}", pasted(u"{[x]}"), u"{a+x^+b}");
    checkBo(u"{a^b}", pasted(u"{[*x*]}"), u"{a&*x*^&b}");
    checkAnn(u"{a^b}", pasted(u"{[a-b-&c&\"*d*\"]}"), u"{a+ac*d*^+b}");
    checkAnn(u"{&a^b&}", pasted(u"{[x]}"), u"{&a&+x^+&b&}");
    checkAnn(u"{-a^b-}", pasted(u"{[x]}"), u"{-a-+x^+-b-}");
    checkAnn(u"{a(b^c)d}", pasted(open), u"{a(b+x~y^+c)d}"); // in a control all is one line
}

TEST_CASE("tracked: text pasted over a selection comes after the deleted text") {
    checkAnn(u"{a[b]c}", pasted(u"{[x]}"), u"{a-b-+x^+c}");
    checkAnn(u"{a+[b]+c}", pasted(u"{[x]}"), u"{a+x^+c}");
    checkAnn(u"{a+([b])+c}", pasted(u"{[x]}"), u"{a+(x^)+c}");
    checkAnn(u"{a[b} {c]d}", pasted(u"{[x]}"), u"{a-b-}- {-c-+x^+d}");
    checkAnn(u"{a[b} T({c]d}) {}", pasted(u"{[x]}"), u"{a-b-+x^+} T({-c-d}) {}");
    checkAnn(u"{+[<1]+=1b>1}", pasted(u"{[x]}"), u"{+-<1-x^+-=1-b->1-}");
}

TEST_CASE("tracked: pasted text that brings its paragraph's properties changes them") {
    checkAnn(u"{^}", pasted(u"H{[x]}"), u"H{+x^+}p");
    checkAnn(u"{[a]}", pasted(u"H{[x]}"), u"H{-a-+x^+}p");
    checkAnn(u"{[a} {b]}S", pasted(u"H{[x]}"), u"{-a-}- H{-b-+x^+}Sp");
    checkAnn(u"{a^}", pasted(u"H{[x]}"), u"{a+x^+}");
}

TEST_CASE("tracked: pasted paragraphs continue the text around them") {
    checkAnn(u"{a^b}", pasted(open), u"{a+x+}+ Q{+y^+b}p");
    checkAnn(u"{a^b}S", pasted(closed), u"{a+x+}+ Q{+y+}+ {^b}S");
    checkAnn(u"c{a^}", pasted(closed), u"c{a+x+}+ Q{+y+}+ c{^}");
    checkAnn(u"c{^b}", pasted(closed), u"H{+x+}+ Q{+y+}+ c{^b}");
    checkAnn(u"c{[a]b}", pasted(closed), u"H{-a-+x+}+p Q{+y+}+ c{^b}"); // x has the look of its own paragraph
    checkAnn(u"c{a[b} N{c]d}", pasted(closed), u"c{a-b-}- N{-c-+x+}+ Q{+y+}+ c{^d}p");
    checkAnn(u"{a[b} T({c}) {d]e}", pasted(closed), u"{a-b-}- T(-{-c-}-) {-d-+x+}+ Q{+y+}+ {^e}");
    checkAnn(u"c{a[b} H{]c}", pasted(closed), u"c{a-b-}- H{+x+}+ Q{+y+}+ c{^c}p");
    checkAnn(u"{a[} {(b]c)d}", pasted(closed), u"{a}- H{+x+}+ Q{+y+}+ {^(-b-c)d}"); // not in the control
    checkAnn(u"{a}- {^b}", pasted(closed), u"{a}- H{+x+}+ Q{+y+}+ {^b}");
}

TEST_CASE("tracked: rows of pasted tables are inserted, with their contents") {
    checkAnn(u"{a^b}", pasted(withTable), u"{a+x+}+ T(+{+y+}+|{+z+}+) {^b}");
    checkBo(u"{^}", pasted(u"{[x} T(T({y} / -{z}) {}) {]}"), u"{&x&}& T(&T(&{&y&}&) {}&) {^}");
    checkAnn(u"{a[b]c}", pasted(onlyTable), u"{a-b-}+ T(+{+y+}+) {^c}");
    checkAnn(u"{[b]c}", pasted(onlyTable), u"{-b-}+- T(+{+y+}+) {^c}"); // nothing of it stays, either way
}

TEST_CASE("tracked: containers and opaque blocks cannot be pasted, but what is in them") {
    const DropReport dropped{{Dropped::ContentControl, 2}, {Dropped::OpaqueContent, 1}, {Dropped::Field, 1}};
    checkAnn(u"{^}", pasted(u"{[x} W({y} T(W({z})) {}) O F({u}) {]}", dropped),
             u"{+x+}+ {+y+}+ T(+{+z+}+) {}+ {+u+}+ {^}");
    checkAnn(u"{a^}", pasted(u"{[} O {]}", {{Dropped::OpaqueContent, 1}}), u"{a}+ {^}");
    checkAnn(u"{^}", pasted(u"{[x} T() {]}", {{Dropped::EmptyTable, 1}}),
             u"{+x+}+ {^}"); // without a row there is nothing to mark
    // Nor from another document.
    checkAnn(u"{^}", paste(copied(u"{[x} W({y}) {]}"), Origin::Other, {{Dropped::ContentControl, 1}}),
             u"{+x+}+ {+y+}+ {^}");
}

TEST_CASE("a paste keeps tables apart where it leaves out a block between them") {
    const DropReport opaque{{Dropped::OpaqueContent, 1}};
    const auto checkBoth = [](std::u16string_view source, const DropReport& dropped,
                              std::u16string_view tracked, std::u16string_view plain) {
        checkAnn(u"{^}", pasted(source, dropped), tracked);
        check(u"{^}", paste(copied(source), Origin::Other, dropped), plain);
    };
    checkBoth(u"{[} T({x}) O T({y}) {]}", opaque, u"{}+ T(+{+x+}+) {}+ T(+{+y+}+) {^}",
              u"{} T({x}) {} T({y}) {^}");
    checkBoth(u"{[} T({x}) O O T({y}) {]}", {{Dropped::OpaqueContent, 2}},
              u"{}+ T(+{+x+}+) {}+ T(+{+y+}+) {^}", u"{} T({x}) {} T({y}) {^}");
    // In a control that goes too, and in a cell.
    checkBoth(u"{[} T({x}) W(O T({y}) {}) {]}", {{Dropped::OpaqueContent, 1}, {Dropped::ContentControl, 1}},
              u"{}+ T(+{+x+}+) {}+ T(+{+y+}+) {}+ {^}", u"{} T({x}) {} T({y}) {} {^}");
    checkBoth(u"{[} T({} T({x}) O T({y}) {}) {]}", opaque, u"{}+ T(+{}+ T(+{+x+}+) {}+ T(+{+y+}+) {}+) {^}",
              u"{} T({} T({x}) {} T({y}) {}) {^}");
    // Only there: not where a control goes, whose edge is no block.
    checkBoth(u"{[} T({x}) W(T({y}) {}) {]}", {{Dropped::ContentControl, 1}},
              u"{}+ T(+{+x+}+) T(+{+y+}+) {}+ {^}", u"{} T({x}) T({y}) {} {^}");
    checkBoth(u"{[} T({x}) O {z} T({y}) T({v}) {]}", opaque,
              u"{}+ T(+{+x+}+) {+z+}+ T(+{+y+}+) T(+{+v+}+) {^}", u"{} T({x}) {z} T({y}) T({v}) {^}");
    checkBoth(u"{[} O T({x}) O {]}", {{Dropped::OpaqueContent, 2}}, u"{}+ T(+{+x+}+) {^}", u"{} T({x}) {^}");
    // In a contents list, which only a paste from another document keeps.
    check(u"{^}", paste(copied(u"{[} F({b} T({x}) O T({y}) {c}) {]}"), Origin::Other, opaque),
          u"{} F({b} T({x}) {} T({y}) {c}) {^}");
    // Without rows a table has no marks, so a tracked paste leaves it out, and says so.
    checkAnn(u"{^}", pasted(u"{[} T({x}) T() T({y}) {]}", {{Dropped::EmptyTable, 1}}),
             u"{}+ T(+{+x+}+) {}+ T(+{+y+}+) {^}");
    check(u"{^}", paste(copied(u"{[} T({x}) T() T({y}) {]}"), Origin::Other, {}),
          u"{} T({x}) T() T({y}) {^}");
}

TEST_CASE("tracked: a paste and a new table obey the limits of the place where they go") {
    // Without tracking the container goes too, and the blocks come in its place.
    checkAnn(u"{[a} F({b} {c]})", pasted(u"{[x}S {y]}", {{Dropped::SectionBreak, 1}}),
             u"{-a-}- F({-b-}- {-c-+x+}+ {+y^+})");
    std::u16string deep = u"{b]}";
    for (int i = 0; i < 32; ++i)
        deep.insert(0, u"W(").append(u")");
    const Marked start = parse(u"{[a} " + deep);
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    editor.setTracking(true);
    const Slice slice = from(start.document, copied(onlyTable));
    CHECK_FALSE(pasteSlice(editor.context(), slice).ok());
    CHECK_FALSE(insertTable(editor.context(), 1, 1).ok());
    editor.setTracking(false);
    CHECK(pasteSlice(editor.context(), slice).ok());
    CHECK(insertTable(editor.context(), 1, 1).ok());
}

TEST_CASE("tracked: a deleted bookmark still has its name") {
    Document document = withBookmark(parse(u"{abc}").document, 7, {{1}, 1}, {{1}, 2}, u"mark");
    const Slice slice = copySlice(document, {{{1}, 1}, {{1}, 2}});
    REQUIRE(slice.content.anchors->size() == 1);
    Editor editor(document);
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    REQUIRE(editor.setSelection({{{1}, 1}, {{1}, 2}}).ok());
    DropReport dropped;
    REQUIRE(editor.run(pasteSlice(editor.context(), slice, &dropped).value()).ok());
    CHECK(dropped == DropReport{{Dropped::Bookmark, 1}});
    CHECK(editor.document().anchors->size() == 1);
}

TEST_CASE("tracked: pasted anchors move with the text") {
    checkAnn(u"{a^b}", pasted(u"{[x(yz)} {(u)v]}"), u"{a+x(yz)+}+ {+(u)v^+b}");
    checkAnn(u"{^b}", pasted(u"{[x(yz)} {(u)v]}"), u"{+x(yz)+}+ {+(u)v^+b}");
    checkAnn(u"{[a]b}", pasted(u"{[x(yz)} {]}"), u"{-a-+x(yz)+}+ {^b}");
}

TEST_CASE("tracked: one paste has one RevisionInfo") {
    Editor editor(parse(u"c{a[b} N{c]d}").document);
    REQUIRE(editor.setSelection(parse(u"c{a[b} N{c]d}").selection).ok());
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    REQUIRE(editor.run(pasted(u"H{[x} T({y}) {]}")(editor.context())).ok());
    const BlockList& blocks = body(editor.document());
    const auto& first = get<Paragraph>(blocks, 0);
    const Ref<RevisionInfo> info = notation::deletionOf(first.mark.marks);
    REQUIRE(info);
    CHECK(notation::deletionOf(first.runs.back().marks) == info);
    CHECK(notation::insertionOf(get<Paragraph>(blocks, 1).mark.marks) == info);
    CHECK(notation::insertionOf(get<Paragraph>(blocks, 1).runs.back().marks) == info);
    const Row& row = *get<Table>(blocks, 2).rows.front();
    CHECK(notation::insertionOf(row.marks) == info);
    CHECK(notation::insertionOf(get<Paragraph>(row.cells.front()->children, 0).mark.marks) == info);
    CHECK(get<Paragraph>(blocks, 3).propsChange->info == info);
}

TEST_CASE("tracked: a paste rejected gives the old document, and accepted the untracked one") {
    for (const std::u16string_view source :
         {u"{[x]}", u"H{[x]}", u"{[x} Q{y]}", u"H{[x} Q{y} {]}", u"H{[} Q{} {]}", u"{[x} T({y}|{z}) {]}",
          u"T({[y}) {]}", u"T({[y}) Q{z]}", u"H{[x} T({y}) T({z}) {]}", u"Q{[x} {]}"})
        for (const std::u16string_view target : {u"{^}",
                                                 u"{^b}",
                                                 u"{a^}S",
                                                 u"{a^b}S",
                                                 u"H{[a]b}",
                                                 u"H{[a]}",
                                                 u"H{a[b]c}",
                                                 u"c{[a} H{b]c}",
                                                 u"c{a[b} H{c]d}S",
                                                 u"c{[a}S H{]b}S",
                                                 u"c{a[b} T({x}) H{c]d}",
                                                 u"{[a} T({x}) c{b]}",
                                                 u"{z} {[a} T({x}) c{b]d}",
                                                 u"{a[b} T({c]d}) {}",
                                                 u"T({a[b}) H{c]d}",
                                                 u"F(H{[a]b} {c}) {}",
                                                 u"F(H{[a} c{b]c} {}) {}",
                                                 u"F(H{^b}) {}",
                                                 u"T({a}) {^} T({b}) {}",
                                                 u"{a(b[c]d)e}",
                                                 u"{a[} {(b]c)d}",
                                                 u"{[<1a]=1b>1}"}) {
            INFO("source:   " << print(parse(source)));
            checkLaws(target, {pasted(source)});
        }
}

// Not past what was pasted: there each key moves over a deleted character instead of deleting another one.
TEST_CASE("tracked: keys after a paste keep both laws") {
    for (const std::u16string_view target :
         {u"H{^b}", u"H{a^b}", u"H{[a]b}", u"c{a[b} H{c]d}", u"c{[a} H{]b}"}) {
        const std::vector<Command> once{pasted(closed), backspace};
        checkLaws(target, once);
        checkLaws(target, {pasted(closed), backspace, backspace, backspace, backspace});
        checkLaws(target, {pasted(open), backspace, backspace, backspace});
        checkLaws(target, {pasted(u"Q{[} L{} {]}"), backspace, backspace});
        checkLaws(target, {pasted(onlyTable), backspace, forward, forward});
        checkLaws(target, {pasted(closed), pasted(open), backspace, backspace, backspace});
    }
}

TEST_CASE("tracked: joining pasted paragraphs keeps the properties to return to") {
    checkAnn(u"Q{+y^+}+ H{b}", forward, u"Q{+y^+b}p");
    checkAnn(u"H{+y^+}+p H{b}", forward, u"H{+y^+b}"); // the old ones again, so nothing has changed
    checkAnn(u"H{-a-+[x+}+p Q{]+y+}+ {b}", forward, u"Q{-a-^+y+}+p {b}");
}

} // namespace de::test::revision_paste
