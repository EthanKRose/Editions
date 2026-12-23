#include "core/commands/slice.h"

#include "support/slices.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <initializer_list>
#include <string_view>
#include <variant>

// Copy and paste as SPEC 5.5 describes them, with documents as text (support/notation.h). Most cases run
// within one document and from another one.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::paste_commands {

// --- Text of one paragraph

TEST_CASE("text of one paragraph goes into the target paragraph and leaves its properties alone") {
    checkPaste(u"{a[bc]d}", u"{x^y}", u"{xbc^y}");
    checkPaste(u"{a]bc[d}", u"{x^y}", u"{xbc^y}");
    checkPaste(u"H{a[$b$c]d}", u"c{*x*^y}", u"c{*x*$b$c^y}");
    checkPaste(u"Hc{[ab]}", u"{x^y}", u"{xab^y}"); // also all of its text
    checkPaste(u"T({a[b]}) {}", u"{x^y}", u"{xb^y}");
    checkPaste(u"{[a~b%c]}", u"{x^y}", u"{xa~b%c^y}");
    checkPaste(u"{a^b}", u"{x[y]z}", u"{x[y]z}"); // nothing was copied, so nothing goes
}

TEST_CASE("all text of a paragraph brings its properties into an empty plain paragraph") {
    checkPaste(u"Hc{[ab]}", u"{^}", u"Hc{ab^}");
    checkPaste(u"Hc{ab]cd[}", u"{^}", u"{cd^}"); // not all of it
    checkPaste(u"Hc{[ab]cd}", u"{^}", u"{ab^}");
    checkPaste(u"H{[ab]}b", u"{^}S", u"H{ab^}S"); // the mark is the target's
    checkPaste(u"H{[ab]}", u"c{^}", u"c{ab^}");   // a centred line stays centred
    checkPaste(u"H{[ab]}", u"n0{^}", u"n0{ab^}");
    checkPaste(u"H{[ab]}", u"Q{^}", u"Q{ab^}");   // in another style
    checkPaste(u"H{[ab]}", u"n1{^}", u"n1{ab^}"); // in a list
    checkPaste(u"H{[ab]}", u"L{^}", u"L{ab^}");   // in the list of its style
    checkPaste(Origin::Same, u"n1l1{[ab]}", u"{^}", u"n1l1{ab^}");
    checkPaste(Origin::Other, u"n1l1{[ab]}", u"{^}", u"n3l1{ab^}");
    checkPaste(u"H{[ab]}", u"T({^}) {}", u"T(H{ab^}) {}");
    checkPaste(u"T(H{[ab]}) {}", u"{^}", u"H{ab^}");
    // Over a selection that leaves an empty paragraph, but not over the text of a content control.
    checkPaste(u"H{[ab]}", u"{[xy]}", u"H{ab^}");
    checkPaste(u"H{[ab]}", u"{[x} {y]}", u"H{ab^}");
    checkPaste(u"H{[ab]}", u"{[x} c{y]}", u"c{ab^}"); // the last one's properties stay
    checkPaste(u"H{[ab]}", u"c{[xy]}", u"c{ab^}");
    checkPaste(u"H{[ab]}", u"c{([xy])}", u"c{(ab^)}");
}

TEST_CASE("pasting over a selection deletes it first") {
    checkPaste(u"{[ab]}", u"{x[yz]w}", u"{xab^w}");
    checkPaste(u"{[ab]}", u"{x]yz[w}", u"{xab^w}");
    checkPaste(u"{[ab]}", u"{x[y} c{z]w}", u"{xab^w}");
    checkPaste(u"{[ab]}", u"{x[y} T({z]w}) {}", u"{xab^} T({w}) {}");
    checkPaste(u"{a[b} H{c]d}", u"{x[y} c{z]w}", u"{xb} H{c^w}");
    checkPaste(u"{a[b} H{c]d}", u"c{x[yz]w}", u"c{xb} H{c^w}");
    checkPaste(u"{[ab]}", u"T({[x}) {y]}", u"{ab^}"); // the whole story
    checkPaste(u"{[a} {b]}", u"T({[x}) W({y]})", u"{a} {b^}");
}

TEST_CASE("pasting text over a selection in one paragraph is one step") {
    Editor editor(parse(u"{x[yz]w}").document);
    REQUIRE(editor.setSelection({{{1}, 1}, {{1}, 3}}).ok());
    const Result<Transaction> done = pasteSlice(editor.context(), copied(u"{[ab]}"));
    REQUIRE(done.ok());
    REQUIRE(done.value().steps.size() == 1);
    CHECK(std::holds_alternative<ReplaceText>(done.value().steps[0]));
}

// --- Several paragraphs

TEST_CASE(
    "the first paragraph goes on, an open last one is joined, and those between keep their properties") {
    checkPaste(u"{a[b} c{cd} H{e]f}", u"{x^y}", u"{xb} c{cd} H{e^y}");
    checkPaste(u"H{a[b} c{c]d}", u"{x^y}", u"{xb} c{c^y}");
    checkPaste(u"H{a[b} c{c]d}", u"{x^y}b", u"{xb} c{c^y}b"); // the mark is the target's
    checkPaste(u"H{a[b} c{c]d}", u"{x^y}S", u"{xb} c{c^y}S");
    checkPaste(u"H{a[b} c{c]d}", u"{^y}", u"H{b} c{c^y}"); // nothing before the caret keeps its look
    checkPaste(u"H{a[b} c{c]d}", u"{x^}", u"{xb} c{c^}");
    checkPaste(u"H{a[b}b c{c]d}", u"{x^y}", u"{xb}b c{c^y}");
    checkPaste(u"{a[} H{b]c}", u"{x^y}", u"{x} H{b^y}");
}

TEST_CASE("the first paragraph also goes on if it was copied whole, and an end that was copied stays") {
    checkPaste(u"H{[ab} c{c]d}", u"{x^y}", u"{xab} c{c^y}");
    checkPaste(u"H{[ab} c{c]d}", u"{^y}", u"H{ab} c{c^y}"); // no empty paragraph before it
    checkPaste(u"H{[ab} c{]cd}", u"{x^y}", u"{xab} {^y}");
    checkPaste(u"H{[ab} c{]cd}", u"{^y}", u"H{ab} {^y}");
    checkPaste(u"H{[ab} c{]cd}", u"{x^}", u"{xab} {^}");
    checkPaste(u"H{a[b} c{]cd}", u"{x^y}", u"{xb} {^y}");
    checkPaste(u"H{[a} c{b} {]}", u"{x^}", u"{xa} c{b} {^}");
    checkPaste(Origin::Other, u"{[a} O H{b]}", u"{^}", u"{a} H{b^}", {{Dropped::OpaqueContent, 1}});
    checkPaste(u"{a[} {]b}", u"c{x^y}", u"c{x} c{^y}"); // only a paragraph end
    checkPaste(u"H{[} c{]}", u"{x^y}", u"{x} {^y}");
}

TEST_CASE("an empty target paragraph takes the properties of the pasted one") {
    checkPaste(u"H{a[b} c{c]d}", u"Q{^}", u"H{b} c{c^}");
    checkPaste(u"H{a[b} c{c]d}", u"Q{^}S", u"H{b} c{c^}S");
    checkPaste(u"H{[ab} c{c]d}", u"Q{^}b", u"H{ab} c{c^}b");
    checkPaste(u"H{[ab} {]}", u"Q{^}", u"H{ab} Q{^}");
}

TEST_CASE("pasting works in every container and story") {
    for (const auto& [source, target, expected] : std::initializer_list<std::array<std::u16string_view, 3>>{
             {u"{a[b} {c]d}", u"T({x^y}|{z}) {}", u"T({xb} {c^y}|{z}) {}"},
             {u"{a[b} {c]d}", u"W({x^y}) {}", u"W({xb} {c^y}) {}"},
             {u"{a[b} {c]d}", u"W({x^y})", u"W({xb} {c^y})"},
             {u"{a[b} {c]d}", u"F({^} {z}) {}", u"F({b} {c^} {z}) {}"},
             {u"{a[b} {c]d}", u"F({z} {^}) {}", u"F({z} {b} {c^}) {}"},
             {u"{[a} T({b}) {]}", u"T({x^}) {}", u"T({xa} T({b}) {^}) {}"},
             {u"{[a} T({b}) {]}", u"F({x^}) {}", u"F({xa} T({b}) {^}) {}"},
             {u"{[ab]}", u"T({^}) {}", u"T({ab^}) {}"}})
        for (const StoryKind kind :
             {StoryKind::Body, StoryKind::Header, StoryKind::Footer, StoryKind::Footnote, StoryKind::Comment})
            checkPaste(source, target, expected, kind);
}

// --- Tables and containers

TEST_CASE("whole tables are copied") {
    checkPaste(u"{[a} T({b}|{c} / {d}|{e}) {f]}", u"{x^y}", u"{xa} T({b}|{c} / {d}|{e}) {f^y}");
    checkPaste(u"{[a} T({b}) {]}", u"{x^y}", u"{xa} T({b}) {^y}");
    checkPaste(u"T({[a}) {b]}", u"{^}", u"T({a}) {b^}");
    checkPaste(u"T({[a}) {b]}", u"{x^y}", u"{x} T({a}) {b^y}");
    checkPaste(u"T({[a}) {b]}", u"{^y}", u"T({a}) {b^y}");
}

TEST_CASE("of a partly selected table the touched rows are copied, with what is selected in them") {
    checkPaste(u"T({z} / {a}|{b[c} / {d}|{e}) {f]g}", u"{^}", u"T({}|{c} / {d}|{e}) {f^}");
    checkPaste(u"{a[b} T({c}|{d]e}|{f} / {g}) {}", u"{^}", u"{b} T({c}|{d}|{}) {^}");
    // Between two cells of one table whole cells are selected.
    checkPaste(u"T({a}|{b[c}|{d} / {e}|{f]g}|{h} / {i}) {}", u"{^}", u"T({bc} / {fg}) {^}");
    checkPaste(u"T({a}|{b[c}|{d]e}|{f}) {}", u"{x^}", u"{x} T({bc}|{de}) {^}");
    checkPaste(u"T({a[b} {c]d}) {}", u"{x^y}", u"{xb} {c^y}"); // inside one cell there is no table
    checkPaste(u"T({a} T({b[c}) {d}|{e]f}) {}", u"{^}", u"T({a} T({bc}) {d}|{ef}) {^}");
    checkPaste(u"{a[b} T({c} T({d]e}) {f}|{g}) {}", u"{^}", u"{b} T({c} T({d}) {}|{}) {^}"); // in two tables
    checkPaste(u"T(c{a}|{[b}) {c]}", u"{^}", u"T(c{}|{b}) {c^}"); // an emptied cell keeps its look
}

TEST_CASE("a container is copied only as a whole") {
    checkPaste(Origin::Same, u"{[a} W({b} {c}) {d]}", u"{^}", u"{a} W({b} {c}) {d^}");
    checkPaste(u"{[a} F({b} {c}) {d]}", u"{^}", u"{a} F({b} {c}) {d^}");
    checkPaste(u"{a[b} W({c]d} {e}) {}", u"{x^y}", u"{xb} {c^y}");
    checkPaste(u"F({a} {b[c}) {d]e}", u"{x^y}", u"{xc} {d^y}");
    checkPaste(u"F({a} {b[c}) W(H{d} T({e}) {f]g})", u"{^}", u"{c} H{d} T({e}) {f^}");
    checkPaste(u"W({[ab} {c]d}) {}", u"{x^y}", u"{xab} {c^y}");
    checkPaste(Origin::Same, u"W({[ab} {cd]})", u"{^}", u"W({ab} {cd}) {^}"); // the whole story
    checkPaste(u"W({[ab]})", u"{x^y}", u"{xab^y}");
}

TEST_CASE("a contents list still starts and ends with a paragraph") {
    checkPaste(u"T({[a}) {b]c}", u"F({^x}) {}", u"F({} T({a}) {b^x}) {}");
    checkPaste(u"T({[a}) {b]c}", u"F(W({^x})) {}", u"F(W({} T({a}) {b^x})) {}");
    checkPaste(u"T({[a}) {b]c}", u"F({z} {^x}) {}", u"F({z} T({a}) {b^x}) {}");
    checkPaste(u"T({[a}) {b]c}", u"W({^x}) {}", u"W(T({a}) {b^x}) {}");
    checkPaste(u"F({[a}) {b]c}", u"F({^x}) {}", u"F({a} {b^x}) {}");
}

// --- The paste table

TEST_CASE("opaque content is pasted within one document, and dropped from another") {
    checkPaste(Origin::Same, u"{[a} O {b]}", u"{^}", u"{a} O {b^}");
    checkPaste(Origin::Other, u"{[a} O {b]}", u"{^}", u"{a} {b^}", {{Dropped::OpaqueContent, 1}});
    checkPaste(Origin::Same, u"{[a} O {b]}", u"T({^}) {}", u"T({a} O {b^}) {}");
    checkPaste(Origin::Other, u"{[a} W({b} T({c})  W({d})) {e]}", u"{^}", u"{a} {b} T({c}) {d} {e^}",
               {{Dropped::ContentControl, 2}});
}

TEST_CASE("complete fields get a new pair, and incomplete ones lose their markers") {
    checkPaste(Origin::Same, u"{[<1=1ab>1]}", u"{x^y}", u"{x<1=1ab>1^y}");
    checkPaste(Origin::Same, u"{[<1=1ab>1]}", u"{<7>7^}", u"{<7>7<8=8ab>8^}");
    checkPaste(Origin::Same, u"{[a<1b} {c>1d]e}", u"{x^y}", u"{xa<1b} {c>1d^y}");
    checkPaste(Origin::Same, u"{[a<3b<4>4]c>3}", u"{x^y}", u"{xab<1>1^y}", {{Dropped::Field, 1}});
    checkPaste(u"{<1[=1a} {b>1]}", u"{x^y}", u"{xa} {b^y}", {{Dropped::Field, 1}});
    checkPaste(u"{[<1]a>1}", u"{x[z]y}", u"{x[z]y}", {{Dropped::Field, 1}}); // nothing is left to paste
    checkPaste(u"{[ab]}", u"{x<1[y>1z]}", u"{xab^}"); // of the replaced text, the partners go
}

TEST_CASE("a paste of which only an empty paragraph is left does nothing") {
    // The paragraph end before the opaque block was deleted, so that the slice starts with the block.
    Slice slice = copied(u"{a[} O {<1]b>1}");
    slice.content = withBody(slice.content, body(slice.content).erase(0));
    for (const std::u16string_view target : {u"{x^y}", u"{^xy}", u"{x[z]y}", u"H{^}"})
        check(
            target,
            [&slice](const EditContext& context) {
                Transaction result =
                    paste(slice, Origin::Other, {{Dropped::OpaqueContent, 1}, {Dropped::Field, 1}})(context);
                CHECK(result.steps.empty()); // steps without effect would be an undo step, and end redo
                return result;
            },
            target);
}

TEST_CASE("anchors at a place are reported when nothing is left around them") {
    // Of `<1[` to `]b>1` only an empty text is left, with a hidden and an ordinary bookmark, and a comment.
    const auto withAnchors = [](std::u16string_view source, Position at) {
        Marked marked = parse(source);
        Paragraph text = p(u"comment");
        text.id = {100000};
        marked.document = withStory(marked.document, {{3}, StoryKind::Comment, blocks(text), {}});
        Comment comment;
        comment.id = {1};
        comment.story = {3};
        marked.document.comments = ref(CommentTable({comment}));
        marked.document = withBookmark(marked.document, 1, at, at, u"place");
        marked.document = withBookmark(marked.document, 2, at, at, u"_hidden");
        marked.document =
            withAnchor(marked.document, AnchorKind::CommentRange, 3, at, at, AnchorPayload{{}, {}, {1}});
        REQUIRE(validate(marked.document).empty());
        return copySlice(marked.document, marked.selection);
    };
    const DropReport lost{{Dropped::Field, 1}, {Dropped::Bookmark, 1}, {Dropped::Comment, 1}};
    const Slice line = withAnchors(u"{[<1]b>1}", {{1}, 1});
    check(u"{x^y}", paste(line, Origin::Same, lost), u"{x^y}");
    check(u"{x^y}", paste(line, Origin::Other, lost), u"{x^y}");
    check(u"{(x^y)}", paste(line, Origin::Other, lost), u"{(x^y)}");

    Slice blocks = withAnchors(u"{a[} O {<1]b>1}", {{3}, 1});
    blocks.content = withBody(blocks.content, body(blocks.content).erase(0));
    DropReport withBlock = lost;
    withBlock[Dropped::OpaqueContent] = 1;
    check(u"{x^y}", paste(blocks, Origin::Other, withBlock), u"{x^y}");
}

TEST_CASE("in another document fields become their text") {
    checkPaste(Origin::Other, u"{[<1=1ab>1]}", u"{x^y}", u"{xab^y}", {{Dropped::Field, 1}});
    checkPaste(Origin::Other, u"{[<1=1ab>1]}", u"{<7>7^}", u"{<7>7ab^}", {{Dropped::Field, 1}});
    checkPaste(Origin::Other, u"{[a<1b} {c>1d]e}", u"{^y}", u"{ab} {cd^y}", {{Dropped::Field, 1}});
    checkPaste(Origin::Other, u"{[a<3b<4>4]c>3}", u"{x^y}", u"{xab^y}", {{Dropped::Field, 2}});
    checkPaste(Origin::Other, u"{[a<1} {b>1]}", u"{(y^z)}", u"{(ya~b^z)}", {{Dropped::Field, 1}});
}

TEST_CASE("section breaks are pasted only where a section may end") {
    checkPaste(u"{[a}S {b]}", u"{^}", u"{a}S {b^}");
    checkPaste(u"{[a}S {b]}", u"W({^})", u"W({a}S {b^})");
    checkPaste(u"{[a} {b]}S", u"{^}", u"{a} {b^}"); // not selected
    checkPaste(u"{[a} F({b} {c}S) {d]}", u"{^}", u"{a} F({b} {c}S) {d^}");
    for (const auto& [target, expected] :
         std::initializer_list<std::array<std::u16string_view, 2>>{{u"T({^}) {}", u"T({a} {b^}) {}"},
                                                                   {u"F({^}) {}", u"F({a} {b^}) {}"},
                                                                   {u"F(W({^})) {}", u"F(W({a} {b^})) {}"},
                                                                   {u"T(W({^})) {}", u"T(W({a} {b^})) {}"}})
        checkPaste(u"{[a}S {b]}", target, expected, {{Dropped::SectionBreak, 1}});
    checkPaste(u"{[a}S F({b}S) {c]}", u"{^}", u"{a} F({b}) {c^}", StoryKind::Header,
               {{Dropped::SectionBreak, 2}});
}

TEST_CASE("note references are pasted only in the body") {
    checkPaste(u"{[a#b]}", u"{x^y}", u"{xa#b^y}");
    checkPaste(u"{[a#b} {#]}", u"T({^}) {}", u"T({a#b} {#^}) {}");
    for (const StoryKind kind :
         {StoryKind::Header, StoryKind::Footer, StoryKind::Footnote, StoryKind::Comment})
        checkPaste(u"{[a#b} {#]c}", u"{x^y}", u"{xab} {^y}", kind, {{Dropped::Note, 2}});
}

TEST_CASE("an inline content control is copied only as a whole") {
    checkPaste(Origin::Same, u"{[a(b(c))d]}", u"{x^y}", u"{xa(b(c))d^y}");
    checkPaste(Origin::Other, u"{[a(b(c))d]}", u"{x^y}", u"{xabcd^y}", {{Dropped::ContentControl, 2}});
    checkPaste(u"{a(b[c)d]}", u"{x^y}", u"{xcd^y}");
    checkPaste(Origin::Same, u"{a(b[(c)d]e)}", u"{x^y}", u"{x(c)d^y}");
    checkPaste(Origin::Same, u"{a([b)} {c(d)]}", u"{x^y}", u"{x(b)} {c(d)^y}");
}

TEST_CASE("inside an inline content control paragraph ends become line breaks and tables text") {
    checkPaste(u"{a[b} c{cd} {e]f}", u"{x(y^z)w}", u"{x(yb~cd~e^z)w}");
    checkPaste(u"{[ab} {]cd}", u"{x(y^z)w}", u"{x(yab~^z)w}");
    checkPaste(u"{[a} T({b}|{c} / {d} {e}|{f}) {g]}", u"{(y^z)}", u"{(ya~b\tc~d~e\tf~g^z)}");
    checkPaste(u"{[a} T({b}|T({c}|{d}) {}) {e]}", u"{(y^z)}", u"{(ya~b\tc\td~~e^z)}");
    checkPaste(u"{[a} W({b}) F({c}S) {d]}", u"{(y^z)}", u"{(ya~b~c~d^z)}",
               {{Dropped::SectionBreak, 1}, {Dropped::ContentControl, 1}, {Dropped::Field, 1}});
    checkPaste(u"{[a} O {b]}", u"{(y^z)}", u"{(ya~b^z)}", {{Dropped::OpaqueContent, 1}});
    checkPaste(u"{[a}b {b]}", u"{(y^z)}", u"{(ya*~*b^z)}"); // the break looks like the mark
    checkPaste(Origin::Same, u"{[a<1} {b>1]}", u"{(y^z)}", u"{(ya<1~b>1^z)}");
    checkPaste(Origin::Same, u"{[a} {b(c)]}", u"{(y^z)}", u"{(ya~b(c)^z)}");
    checkPaste(u"{[a} {b]}", u"{(yz^)w}", u"{(yz)a} {b^w}"); // at its edge the caret is outside
}

TEST_CASE("pasting over the text of an inline content control fills it in") {
    checkPaste(u"{[ab]}", u"{x([yz])w}", u"{x(ab^)w}");
    checkPaste(u"{[a} {b]}", u"{x([yz])w}", u"{x(a~b^)w}");
    checkPaste(u"{[a} {b]}", u"{x([y]z)w}", u"{x(a~b^z)w}");
    checkPaste(u"{[a} {b]}", u"{x[(y)z]w}", u"{xa} {b^w}"); // more than its text
}

// --- Links and lists

TEST_CASE("a pasted link is a link of its own") {
    checkPaste(u"{[_ab_]c}", u"{x^y}", u"{x_ab_^y}");
    checkPaste(u"{_a[b_c]}", u"{x^y}", u"{x_b_c^y}");
    Editor editor(parse(u"{_ab_^}").document);
    const Slice link = copySlice(editor.document(), {{{1}, 0}, {{1}, 2}});
    REQUIRE(editor.setSelection({{{1}, 2}, {{1}, 2}}).ok());
    REQUIRE(editor.run(pasteSlice(editor.context(), link).value()).ok());
    CHECK(print(editor.document(), editor.selection()) == "{_ab__ab_^}");
}

TEST_CASE("a list goes on within its document, and is a new one in another") {
    checkPaste(Origin::Same, u"n1l1{[a} L{b} {c]}", u"{^}", u"n1l1{a} L{b} {c^}");
    checkPaste(Origin::Other, u"n1l1{[a} n2{b} n1{c} n0{d} {e]}", u"{^}", u"n3l1{a} n4{b} n3{c} n0{d} {e^}");
    checkPaste(Origin::Other, u"L{[a} {b]}", u"{^}", u"L{a} {b^}"); // the target's style brings its list
}

// --- Tracked changes

TEST_CASE("copying takes the text as if its tracked changes were accepted") {
    checkPaste(u"{[a+b+c]}", u"{^}", u"{abc^}");
    checkPaste(u"{[a}+ {b]}", u"{^}", u"{a} {b^}");
    CHECK(copied(u"{[a+b+}+ T({c}+) {d]}").content == copied(u"{[ab} T({c}) {d]}").content);
}

} // namespace de::test::paste_commands
