#include "core/commands/resolve_revisions.h"
#include "core/commands/text.h"

#include "support/commands.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <variant>

// SPEC 5.5, rule by rule. support/notation.h explains how the documents are written.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::text_commands {

namespace {

Transaction backspace(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeBefore);
}
Transaction forward(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeAfter);
}
Transaction wordBefore(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::WordBefore);
}
Transaction wordAfter(const EditContext& context) { return deleteSelection(context, DeleteUnit::WordAfter); }
Transaction enter(const EditContext& context) { return splitParagraph(context); }

Command type(std::u16string text) {
    return [text = std::move(text)](const EditContext& context) { return insertText(context, text); };
}

} // namespace

// --- Deleting

TEST_CASE("deleting inside a paragraph") {
    for (const Command& command : std::initializer_list<Command>{backspace, forward, wordBefore, wordAfter}) {
        check(u"{ab[cd]e}", command, u"{ab^e}");
        check(u"{ab]cd[e}", command, u"{ab^e}"); // selected backwards
        check(u"{[abc]}S", command, u"{^}S");
    }
}

TEST_CASE("without a selection one grapheme cluster goes") {
    check(u"{ab^c}", backspace, u"{a^c}");
    check(u"{ab^c}", forward, u"{ab^}");
    check(u"{ae\u0301^b}", backspace, u"{a^b}");
    check(u"{a^e\u0301b}", forward, u"{a^b}");
    check(u"{a\U0001F469\u200D\U0001F469^b}", backspace, u"{a^b}");
    check(u"{a%^b}", backspace, u"{a^b}"); // an inline object
    check(u"{a^%b}", forward, u"{a^b}");
}

TEST_CASE("places inside a grapheme cluster count from its start") {
    check(u"{ae^\u0301b}", backspace, u"{^e\u0301b}");
    check(u"{ae^\u0301b}", forward, u"{a^b}");
    check(u"{a[be]\u0301c}", backspace, u"{a^e\u0301c}");
    check(u"{ae[\u0301b]c}", backspace, u"{a^c}");
    check(u"{ae^\u0301b}", type(u"x"), u"{ax^e\u0301b}");
    check(u"{ae^\u0301b}", enter, u"{a} {^e\u0301b}");
}

TEST_CASE("a caret never ends inside a cluster that an edit made") {
    check(u"{e[~]\u0301b}", backspace, u"{e\u0301^b}");
    check(u"{^\u0301b}", type(u"e"), u"{e\u0301^b}");
}

TEST_CASE("without a selection one word goes, with the spaces between it and the caret") {
    check(u"{one two^ three}", wordBefore, u"{one ^ three}");
    check(u"{one two  ^three}", wordBefore, u"{one ^three}");
    check(u"{one t^wo}", wordBefore, u"{one ^wo}");
    check(u"{one, ^two}", wordBefore, u"{one^two}");
    check(u"{  ^one}", wordBefore, u"{^one}");
    check(u"{one^ two three}", wordAfter, u"{one^ three}");
    check(u"{^one two}", wordAfter, u"{^ two}");
    check(u"{one^  }", wordAfter, u"{one^}");
    // Line breaks and objects are words of their own.
    check(u"{one~^two}", wordBefore, u"{one^two}");
    check(u"{one~ ^two}", wordBefore, u"{one~^two}");
    check(u"{one% ^two}", wordBefore, u"{one%^two}");
    check(u"{one^ ~two}", wordAfter, u"{one^~two}");
    check(u"{one^%two}", wordAfter, u"{one^two}");
}

TEST_CASE("joining keeps the first paragraph's properties unless it is empty, and always the second mark") {
    for (const Command& command : std::initializer_list<Command>{backspace, wordBefore}) {
        check(u"c{one}b H{^two}", command, u"c{one^two}");
        check(u"c{} H{^two}", command, u"H{^two}");
        check(u"c{} H{^}b", command, u"H{^}b");
        check(u"c{one} H{^}", command, u"c{one^}");
        check(u"{one}S {^two}", command, u"{one^two}"); // the section break of the first one goes
        check(u"{one} {^two}S", command, u"{one^two}S");
        check(u"{one} {^two}+", command, u"{one^two}+");
    }
    for (const Command& command : std::initializer_list<Command>{forward, wordAfter}) {
        check(u"c{one^}S H{two}b", command, u"c{one^two}b");
        check(u"c{^} H{two}S", command, u"H{^two}S");
        check(u"{one^} n1{two}", command, u"{one^two}");
    }
}

TEST_CASE("deleting backwards at the start of a list item first ends its list formatting") {
    check(u"n1{a} n1l2{^b}", backspace, u"n1{a} {^b}");
    check(u"n1{a} {^b}", backspace, u"n1{a^b}");
    check(u"{a} cn2{^b}", wordBefore, u"{a} c{^b}");
    check(u"{a} L{^b}", backspace, u"{a} Ln0{^b}"); // a list from the style
    check(u"{a} Ln0{^b}", backspace, u"{a^b}");
    check(u"n1{^}", backspace, u"{^}");
    check(u"n1{a} n1{b^c}", backspace, u"n1{a} n1{^c}");
    check(u"{a} n1{^b}", forward, u"{a} n1{^}");
}

TEST_CASE("at an edge only the caret moves, into the nearest paragraph") {
    check(u"{a} T({b}|{c}) {^d}", backspace, u"{a} T({b}|{c^}) {d}");
    check(u"{a} T({b}|{c}) {^}", backspace, u"{a} T({b}|{c^}) {}");
    check(u"T({a}|{^b}) {}", backspace, u"T({a^}|{b}) {}");
    check(u"{x} T({^a}) {}", backspace, u"{x^} T({a}) {}");
    check(u"{x} W({^a}) {}", backspace, u"{x^} W({a}) {}");
    check(u"F({a} {b}) H{^c}", backspace, u"F({a} {b^}) H{c}");
    check(u"{a} O {^b}", backspace, u"{a^} O {b}");
    check(u"{^a} {b}", backspace, u"{^a} {b}"); // the start of the story

    check(u"{a^} T({b}|{c}) {d}", forward, u"{a} T({^b}|{c}) {d}");
    check(u"T({a^}|{b}) {}", forward, u"T({a}|{^b}) {}");
    check(u"T({a^}) {b}", forward, u"T({a}) {^b}");
    check(u"W({a^}) {b}", wordAfter, u"W({a}) {^b}");
    check(u"{a^} F({b}) {}", forward, u"{a} F({^b}) {}");
    check(u"{a^} O {b}", forward, u"{a} O {^b}");
    check(u"{a} {b^}", forward, u"{a} {b^}");
}

TEST_CASE("deleting across paragraphs joins the ends") {
    check(u"{a[b} {c} {d]e}", backspace, u"{a^e}");
    check(u"{a]b} {c} {d[e}", backspace, u"{a^e}");
    check(u"c{[ab} {c} H{d]e}b", backspace, u"H{^e}b");
    check(u"c{a[b} H{cd]}", backspace, u"c{a^}");
    check(u"{a[b}S {c}S {d]e}S", backspace, u"{a^e}S");
    check(u"{[a} H{b]}", backspace, u"H{^}");
    check(u"n1{a} n1{[b} n1{]c}", backspace, u"n1{a} n1{^c}");
}

TEST_CASE("a table, container or opaque block between the ends goes, and the ends are joined") {
    check(u"{a[b} T({x}|{y} / {z}) {c]d}", backspace, u"{a^d}");
    check(u"{a[b} W({x} T({y}) {}) {c]d}", backspace, u"{a^d}");
    check(u"{a[b} F({x}) O {c]d}", backspace, u"{a^d}");
    check(u"{a} {[} O {]b}", backspace, u"{a} {^b}");
    check(u"{a[} W({x}S) {]b}", backspace, u"{a^b}");
}

TEST_CASE("a table with an end of the selection inside keeps all rows and cells") {
    check(u"{a[b} T({x} {y}|{z} / {u}|{v]w}) {e}", backspace, u"{a^} T({}|{} / {}|{w}) {e}");
    check(u"T({a[b}|{c} / {d}|{e}) {f]g}", backspace, u"T({a^}|{} / {}|{}) {g}");
    check(u"T({a}|T({b[c} / {d}) {}|{e}) {f]g}", backspace, u"T({a}|T({b^} / {}) {}|{}) {g}");
    check(u"T({[a}|{b]}) {}", backspace, u"T({^}|{}) {}");
    check(u"T({a[b}) T({c]d}) {}", backspace, u"T({a^}) T({d}) {}");
    check(u"T(T({a[b}) {c}|{d}) {e]}", backspace, u"T(T({a^}) {}|{}) {}");
}

TEST_CASE("a cleared cell or container keeps one empty paragraph that looks like its last one") {
    check(u"{a[b} T(c{x} H{y}b|T({z}) Q{}) {e]f}", backspace, u"{a^f}");
    check(u"{a[b} T(c{x} H{y}b|T({z}) Q{}|{u]}) {}", backspace, u"{a^} T(H{}b|Q{}|{}) {}");
    check(u"T({[b} c{c}b) {e]f}", backspace, u"T(c{^}b) {f}");
    check(u"T({a[b} c{c}b) {e]f}", backspace, u"T({a^}b) {f}");
    check(u"W(T({a[b}) W({x} c{y})) {c]d}", backspace, u"W(T({a^}) c{}) {d}");
    check(u"W({a[b} W({x} c{y}b)) {c]d}", backspace, u"W({a^}) {d}");
    check(u"W(W({a[b}) W({x})) {c]d}", backspace, u"W(W({a^})) {d}");
}

TEST_CASE("ends in different containers are not joined") {
    check(u"W({a[b}) {c]d}", backspace, u"W({a^}) {d}");
    check(u"W({a[b}) {x} W({c]d})", backspace, u"W({a^}) W({d})");
    check(u"{a[b} F(H{c]d} {e}) {}", backspace, u"{a^} F(H{d} {e}) {}");
    check(u"F({a} {[b}) {c]d}", backspace, u"F({a} {^}) {d}");
    check(u"F({a} {b[c} {d}S) {e]f}", backspace, u"F({a} {b^}S) {f}");
    check(u"W({a[b}) {x} {c]d}", backspace, u"W({a^}) {d}");
}

TEST_CASE("a selected paragraph mark with nothing to join with follows the edge rules of SPEC 6.5") {
    check(u"{a[b}S T({c]}) {}", backspace, u"{a^}S T({}) {}");     // stays: there is text
    check(u"{a[b}+ T({c]}) {}", backspace, u"{a^} T({}) {}");      // and is no longer tracked
    check(u"{x} {[ab} T({c]d}) {}", backspace, u"{x} T({^d}) {}"); // goes: nothing is left
    check(u"{x} {[} W({c]d}) {}", backspace, u"{x} W({^d}) {}");
    check(u"T({x[y}) {} T({c]d}) {}", backspace, u"T({x^}) T({d}) {}");
}

TEST_CASE("a contents list still starts with a paragraph after deleting") {
    check(u"{q[r} F(c{a} {b} T({c]d}) {e}) {}", backspace, u"{q^} F(c{} T({d}) {e}) {}");
    check(u"{q[r} F(W({a} T({b]c}) {}) {d}) {}", backspace, u"{q^} F(W({} T({c}) {}) {d}) {}");
    check(u"{q} F({[a} T({b]c}) {e}) {}", backspace, u"{q} F({^} T({c}) {e}) {}");
    check(u"{q[r} F({a} W({b]c})) {}", backspace, u"{q^} F(W({c})) {}");
    check(u"{q[r} F({a} W({x} T({b]c}) {})) {}", backspace, u"{q^} F({} W(T({c}) {})) {}");
    check(u"{q[r} F(W({a}) W({x} T({b]c}) {})) {}", backspace, u"{q^} F(W({} T({c}) {})) {}");
    check(u"{q[r} F(F({a}) T() c{x} T({b]c}) {}) {}", backspace, u"{q^} F(c{} T({c}) {}) {}");
    check(u"{q[r} F(W({a} c{b}) T({c]d}) {e}) {}", backspace, u"{q^} F(c{} T({d}) {e}) {}");
}

TEST_CASE("deleting a field marker deletes its partners, wherever they are, and nothing else") {
    check(u"{a<1b} {c=1d} {e[>1]f}", backspace, u"{ab} {cd} {e^f}");
    check(u"{a[<1]b} T({c>1d}) {}", forward, u"{a^b} T({cd}) {}");
    check(u"{a<1[b>1c]d<2e>2}", backspace, u"{a^d<2e>2}");
    check(u"{<1a[b} {c>1]d}", backspace, u"{a^d}");
    check(u"{<1a[b} T({<2x>2c>1]d}) {}", backspace, u"{a^} T({d}) {}");
    check(u"{a[<1x=1y>1]b}", backspace, u"{a^b}");
    check(u"{<1a[b]c>1}", backspace, u"{<1a^c>1}");
    check(u"{<1a[>1]b}", type(u"x"), u"{ax^b}");
    check(u"{a[<1} {b]c>1}", type(u"x"), u"{ax^c}");
}

TEST_CASE("without a selection deleting steps over field markers and leaves them alone") {
    check(u"{<1ab>1^c}", backspace, u"{<1a>1^c}");
    check(u"{a^<1b>1}", forward, u"{a^<1>1}");
    check(u"{a^<1=1b>1}", forward, u"{a^<1=1>1}");
    check(u"{ae<1\u0301^>1}", backspace, u"{a<1^>1}"); // a marker inside what is shown as one character
    check(u"{one <1^two>1}", wordBefore, u"{<1^two>1}");
    check(u"{one<1two^>1}", wordBefore, u"{<1^>1}");
    check(u"{^on<1e two>1}", wordAfter, u"{^<1 two>1}");
}

TEST_CASE("only field markers between the caret and the edge count as the edge") {
    for (const Command& command : std::initializer_list<Command>{backspace, wordBefore}) {
        check(u"{a} {<1^b>1}", command, u"{a<1^b>1}");
        check(u"{a<1} {>1^b}", command, u"{a<1>1^b}");
        check(u"n1{<1^b>1}", command, u"{<1^b>1}");
        check(u"T({a}) {<1^b>1}", command, u"T({a^}) {<1b>1}");
        check(u"{<1^b>1}", command, u"{<1^b>1}");
    }
    for (const Command& command : std::initializer_list<Command>{forward, wordAfter}) {
        check(u"{a^<1} {b>1}", command, u"{a^<1b>1}");
        check(u"{<1a^>1} T({b}) {}", command, u"{<1a>1} T({^b}) {}");
    }
}

TEST_CASE("an empty paragraph beside a table or container goes, and the caret moves into that") {
    for (const Command& command : std::initializer_list<Command>{backspace, wordBefore}) {
        check(u"{a} T({b}|{c}) {^} {d}", command, u"{a} T({b}|{c^}) {d}");
        check(u"T({a}) c{^} H{b}", command, u"T({a^}) H{b}");
        check(u"W({a}) {^} {b}", command, u"W({a^}) {b}");
        check(u"F({a}) {^} T({b}) {}", command, u"F({a^}) T({b}) {}");
        check(u"T({a}) {^} O {b}", command, u"T({a^}) O {b}");
        check(u"T({a}) n1{^} {b}", command, u"T({a}) {^} {b}"); // first the list
    }
    for (const Command& command : std::initializer_list<Command>{forward, wordAfter}) {
        check(u"{^} T({b}) {d}", command, u"T({^b}) {d}");
        check(u"{a} {^} W({b}) {}", command, u"{a} W({^b}) {}");
        check(u"T({a}) {^} F({b}) {}", command, u"T({a}) F({^b}) {}");
        check(u"F({^} W({b}) {}) {}", command, u"F(W({^b}) {}) {}");
    }
}

TEST_CASE("an empty paragraph beside a table or container stays where it is needed") {
    check(u"T({a}) {^}", backspace, u"T({a^}) {}"); // last in its container
    check(u"W({a}) {^}", backspace, u"W({a^}) {}");
    check(u"T({a}) {^} T({b}) {}", backspace, u"T({a^}) {} T({b}) {}"); // between two tables
    check(u"T({a}) {^} T({b}) {}", forward, u"T({a}) {} T({^b}) {}");
    check(u"F({^} T({b}) {}) {}", forward, u"F({} T({^b}) {}) {}"); // first in a contents list
    check(u"F({^}+ T({b}) {}) {}", forward, u"F({}+ T({^b}) {}) {}");
    check(u"{a} O {^} {b}", backspace, u"{a^} O {} {b}");
    check(u"{^} T({a}) {}", backspace, u"{^} T({a}) {}"); // each key looks only its own way
    check(u"{x} W({^} T({a}) {}) {}", backspace, u"{x^} W({} T({a}) {}) {}");
    check(u"{a} T({b}) {^} {c}", forward, u"{a} T({b}) {^c}");
    check(u"T({a}) {^} O {b}", forward, u"T({a}) {} O {^b}");
    check(u"T({a}) {^b} {c}", backspace, u"T({a^}) {b} {c}"); // not empty
}

TEST_CASE("a selection from the first to the last position of a story covers everything in it") {
    for (const StoryKind kind :
         {StoryKind::Body, StoryKind::Header, StoryKind::Footnote, StoryKind::Comment}) {
        // What stays looks like the last paragraph, as after joining them all.
        check(u"T({[a}) c{b]}b", backspace, u"c{^}b", kind);
        check(u"{[a} T({b}|{c}) {d]}", forward, u"{^}", kind);
        check(u"{[a} W({b} c{c]}b)", backspace, u"c{^}b", kind);
        check(u"F({]a} {b[})", backspace, u"{^}", kind);
        check(u"O T() {[a} {b]}", backspace, u"{^}", kind);
        // In one paragraph what is around it stays, such as a content control that is all of a header.
        check(u"W({[ab]})", backspace, u"W({^})", kind);
        check(u"W({[ab]})", type(u"x"), u"W({x^})", kind);
        check(u"O T() {[ab]}", backspace, u"O T() {^}", kind);
        check(u"H{[a} {b]}+", backspace, u"{^}+", kind);
        check(u"T({[a}) {b]}", type(u"x"), u"{x^}", kind);
        check(u"T({[a}) {b]}", enter, u"{} {^}", kind);
    }
    check(u"T({[a}) W({b}S {c]}S)", backspace, u"{^}S"); // the last section stays
    // Less than everything, or not selected.
    check(u"T({[a}) {b]c}", backspace, u"T({^}) {c}");
    check(u"T({a[b}) {c]}", backspace, u"T({a^}) {}");
    check(u"{a} F({b]} {c[})", backspace, u"{a} F({b^})");
    check(u"O {^a}", forward, u"O {^}");
    check(u"W({a^})", backspace, u"W({^})");
}

TEST_CASE("a field whose saved result holds a partner of a deleted marker stays, without that") {
    // Only a damaged file has this, but the result must be valid all the same. The inner field also holds the
    // start of another one, which is complete and stays.
    const auto marker = [](MarkerRole role, std::uint64_t pair) {
        return obj(OpaqueInline{emptyOf<OpaqueXml>(), role, {pair}});
    };
    Field inner;
    inner.cached = slice(
        {r(u"1", bold()), marker(MarkerRole::FieldSeparate, 1), r(u"2"), marker(MarkerRole::FieldBegin, 2)});
    Field field;
    field.cached = slice({r(u"keep"), obj(inner), r(u"more")});
    const Paragraph first =
        p({r(u"x"), marker(MarkerRole::FieldBegin, 1), r(u"y"), obj(field), marker(MarkerRole::FieldEnd, 1)});
    const Paragraph second = p({r(u"c"), marker(MarkerRole::FieldEnd, 2)});
    Field innerLeft;
    innerLeft.cached = slice({r(u"1", bold()), r(u"2"), marker(MarkerRole::FieldBegin, 2)});
    Field left;
    left.cached = slice({r(u"keep"), obj(innerLeft), r(u"more")});
    const Paragraph firstLeft = p({r(u"y"), obj(left)});

    const auto inBody = [&](const Paragraph& one) { return doc(one, second); };
    const auto inTable = [&](const Paragraph& one) { return doc(table(row(cell(one, second))), p()); };
    const auto checkBoth = [&](const Document& document, const Document& wanted) {
        REQUIRE(validate(document).empty());
        const BlockId block = paragraphsOf(document).begin()->first;
        for (const bool isTracking : {false, true}) {
            INFO("tracking " << isTracking);
            Editor editor(document);
            editor.setTracking(isTracking);
            editor.setAuthor(u"Ann");
            REQUIRE(editor.setSelection({{block, 0}, {block, 2}}).ok());
            REQUIRE(editor.run(backspace(editor.context())).ok());
            const Document edited = editor.document();
            if (isTracking) {
                REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Reject)).ok());
                CHECK(editor.document() == document);
                REQUIRE(editor.undo());
                CHECK(editor.document() == edited);
                REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
            }
            CHECK(equalIgnoringBlockIds(editor.document(), wanted));
            while (editor.undo()) {
            }
            CHECK(editor.document() == document);
        }
    };
    checkBoth(inBody(first), inBody(firstLeft));
    checkBoth(inTable(first), inTable(firstLeft));

    // Mine goes for real, also from the saved result.
    const auto mine = [](Paragraph paragraph) {
        for (Run& run : paragraph.runs)
            run.marks = notation::insertedByAnn();
        return paragraph;
    };
    Editor editor(inBody(mine(first)));
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    REQUIRE(editor.setSelection({{{1}, 0}, {{1}, 2}}).ok());
    REQUIRE(editor.run(backspace(editor.context())).ok());
    // The field holds a marker of another one, whose end is not mine: so its own marker is only marked too.
    CHECK(get<Paragraph>(body(editor.document()), 0).objects.size() == 3);
    REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
    CHECK(equalIgnoringBlockIds(editor.document(), inBody(firstLeft)));
    Editor all(doc(mine(first), mine(second)));
    all.setTracking(true);
    all.setAuthor(u"Ann");
    REQUIRE(all.setSelection({{{1}, 0}, {{1}, 2}}).ok());
    REQUIRE(all.run(backspace(all.context())).ok());
    CHECK(equalIgnoringBlockIds(all.document(), doc(mine(firstLeft), mine(second))));
}

TEST_CASE("anchors over all of a cleared cell are lost, and longer ones still start in it") {
    // Two bookmarks: over both paragraphs of the second cell, and from there into the last paragraph.
    Document document = parse(u"{ab} T({c}|{de} {fg}) {h}").document;
    document.anchors = ref(AnchorTable(
        {{{{1}, AnchorKind::Bookmark, {{7}, 0}, {{8}, 2}}, ref(AnchorPayload{u"cell", {}, {}})},
         {{{2}, AnchorKind::Bookmark, {{7}, 1}, {{9}, 1}}, ref(AnchorPayload{u"longer", {}, {}})}}));
    REQUIRE(validate(document).empty());
    for (const Position end : {Position{{8}, 2}, Position{{9}, 0}}) { // in the cell, and after it
        Editor editor(document);
        REQUIRE(editor.setSelection({{{5}, 0}, end}).ok());
        REQUIRE(editor.run(backspace(editor.context())).ok());
        CHECK(print(editor.document(), editor.selection()) == "{ab} T({^} | {}) {h}");
        REQUIRE(editor.document().anchors->size() == 1);
        CHECK(editor.document().anchors->anchors()[0] ==
              Anchor{{2}, AnchorKind::Bookmark, {{7}, 0}, {{9}, 1}});
        REQUIRE(editor.undo());
        CHECK(editor.document() == document);
    }
}

TEST_CASE("a long deletion takes few steps") {
    std::vector<Block> many;
    for (std::uint64_t id = 1; id <= 1000; ++id) {
        Paragraph each = p(u"text");
        each.id = {id};
        many.push_back(block(each));
    }
    Editor editor(withBody(doc(p()), BlockList(many)));
    REQUIRE(editor.setSelection({{{10}, 2}, {{900}, 2}}).ok());
    CHECK(backspace(editor.context()).steps.size() <= 4);
}

// --- Typing

TEST_CASE("typed text goes to the caret and looks like its surroundings") {
    check(u"{ab^c}", type(u"x"), u"{abx^c}");
    check(u"{*b*^c}", type(u"x"), u"{*bx*^c}"); // like the character before
    check(u"{a^*b*}", type(u"x"), u"{ax^*b*}");
    check(u"{^*b*}", type(u"x"), u"{*x^b*}"); // at the start like the one after
    check(u"{^}b", type(u"x"), u"{*x*^}b");   // in an empty paragraph like the mark
    check(u"{a^}b", type(u"x"), u"{ax^}b");
    check(u"{a^b}", type(u""), u"{a^b}");
}

TEST_CASE("typed text continues a link only strictly inside, and never a tracked change") {
    check(u"{_a^b_}", type(u"x"), u"{_ax^b_}");
    check(u"{_a*^b*_}", type(u"x"), u"{_ax*^b*_}");
    check(u"{_ab_^c}", type(u"x"), u"{_ab_x^c}");
    check(u"{^_ab_}", type(u"x"), u"{x^_ab_}");
    check(u"{_a_^_b_}", type(u"x"), u"{_a_x^_b_}"); // between two links
    check(u"{_a[bc]d_}", type(u"x"), u"{_ax^d_}");
    check(u"{+a^b+}", type(u"x"), u"{+a+x^+b+}");
}

TEST_CASE("typing over a selection deletes and joins first, then inserts") {
    check(u"{a[bc]d}", type(u"x"), u"{ax^d}");
    check(u"{a]bc[d}", type(u"x"), u"{ax^d}");
    check(u"{a*[b]*}", type(u"x"), u"{a*x^*}");
    check(u"{a[b} {c]d}", type(u"x"), u"{ax^d}");
    check(u"c{[ab} H{c]d}", type(u"x"), u"H{x^d}");
    check(u"{a[b} T({c]d}) {}", type(u"x"), u"{ax^} T({d}) {}");
    check(u"{q} {[} T({c]d}) {}", type(u"x"), u"{q} T({x^d}) {}");
    check(u"{a[b]c}", type(u""), u"{a^c}");
}

TEST_CASE(
    "text typed over a selection looks like the first character that is in no link and no note reference") {
    check(u"{$a$[*_b_*c]d}", type(u"x"), u"{$a$x^d}");
    check(u"{$a$[*#_b_*} {*c*]d}", type(u"x"), u"{$a$*x*^d}");
    check(u"{$a$[*_b_#*]c}", type(u"x"), u"{$ax$^c}"); // nothing else is selected: like new text
    check(u"{*_[a]_*}", type(u"x"), u"{x^}");
    check(u"{_$a$*[b]c*_}", type(u"x"), u"{_$ax$^*c*_}"); // strictly inside the link, which stays
    check(u"{a[$b$*c*} {d]e}", type(u"x"), u"{a$x$^e}");
    check(u"{a[} {*b*]c}", type(u"x"), u"{a*x*^c}");
    check(u"{a[} T({} {*b*]c}) {}", type(u"x"), u"{a*x*^} T({c}) {}");
    check(u"{*a*[} {]b}", type(u"x"), u"{*ax*^b}"); // only a paragraph mark
}

TEST_CASE("text typed directly after a link or note reference looks like the text before that") {
    check(u"{$a$*_b_*^}", type(u"x"), u"{$a$*_b_*$x$^}");
    check(u"{$a$*_b_#*^c}", type(u"x"), u"{$a$*_b_#*$x$^c}");
    check(u"{*_b_*^c}", type(u"x"), u"{*_b_*x^c}"); // nothing before it: like the paragraph's style
    check(u"{*#*^}b", type(u"x"), u"{*#*x^}b");
    check(u"{*_a_^_b_*}", type(u"x"), u"{*_a_*x^*_b_*}");
    check(u"{*%*^}", type(u"x"), u"{*%x*^}");             // another object
    check(u"{_$a$*b^c*_}", type(u"x"), u"{_$a$*bx^c*_}"); // inside the link
    check(u"{^*_b_*}", type(u"x"), u"{*x*^*_b_*}");       // before it
}

TEST_CASE("typing over a selection in one paragraph is one step, so a content control can be filled in") {
    check(u"{a([bc])d}", type(u"x"), u"{a(x^)d}");
    check(u"{a([bc])d}", backspace, u"{a^d}");
    const Marked start = parse(u"{a[bc]d}");
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    const Transaction typed = insertText(editor.context(), u"x");
    REQUIRE(typed.steps.size() == 1);
    CHECK(std::holds_alternative<ReplaceText>(typed.steps[0]));
}

TEST_CASE("typed text is made legal, and line ends become line breaks") {
    check(u"{^}", type(u"a\r\nb\rc\nd\te"), u"{a~b~c~d\te^}");
    check(u"{^}", type(u"\r\r\n"), u"{~~^}");
    check(u"{^}", type(u"a\uFFFC\x0001\xD83D"), u"{a\uFFFD\uFFFD\uFFFD^}");
}

TEST_CASE("an input method can replace a range other than the selection") {
    const auto replace = [](std::uint64_t a, std::uint32_t from, std::uint64_t b, std::uint32_t to,
                            const char16_t* text) {
        return [=](const EditContext& context) {
            return insertText(context, text, TextRange{{{a}, from}, {{b}, to}});
        };
    };
    check(u"{abc} {d^}", replace(1, 1, 1, 2, u"x"), u"{ax^c} {d}");
    check(u"{abc} {d^}", replace(1, 2, 1, 1, u"x"), u"{ax^c} {d}");     // in any order
    check(u"{a*e*^}", replace(1, 1, 1, 2, u"\u00E9"), u"{a*\u00E9*^}"); // looks like what it replaces
    check(u"{a[bc]d}", replace(1, 0, 1, 0, u"x"), u"{x^abcd}");         // not the selection as well
    check(u"{ab} {cd^}", replace(1, 1, 2, 1, u"x"), u"{ax^d}");
    check(u"{ab^}", replace(1, 0, 1, 1, u""), u"{^b}");
    check(u"{ab^}", replace(77, 0, 77, 1, u"x"), u"{ab^}"); // no such paragraph
}

TEST_CASE("text from an input method takes the selection along") {
    const auto replace = [](std::uint32_t from, std::uint32_t to, const char16_t* text) {
        return [=](const EditContext& context) {
            return insertComposed(context, text, TextRange{{{1}, from}, {{1}, to}});
        };
    };
    check(u"{ab[cd]ef}", replace(1, 5, u"x"), u"{ax^f}");
    check(u"{ab[cd]ef}", replace(0, 1, u"x"), u"{x^bef}");
    check(u"{ab[cd]ef}", replace(5, 6, u"x"), u"{abex^}");
    check(u"{ab[cd]ef}", replace(5, 6, u""), u"{abe^}");
    check(u"{ab[c} {d]ef}", replace(0, 1, u"x"), u"{x^bef}");
    check(u"{ab^cd}", replace(0, 1, u"x"), u"{x^bcd}");
    check(u"{ab[cd]ef}", replace(0, 1, u"x"), u"{-a-+x^+b-cd-ef}", StoryKind::Body, u"Ann");
    check(u"{ab[cd]ef}", replace(5, 6, u"x"), u"{ab-cd-e-f-+x^+}", StoryKind::Body, u"Ann");
}

TEST_CASE("an input method can replace a part of a grapheme cluster") {
    const auto replace = [](std::uint32_t from, std::uint32_t to, const char16_t* text) {
        return [=](const EditContext& context) {
            return insertText(context, text, TextRange{{{1}, from}, {{1}, to}});
        };
    };
    check(u"{\u0915\u093F^}", replace(1, 2, u"\u0940"), u"{\u0915\u0940^}");
    check(u"{e\u0301^}", replace(1, 2, u"\u0300"), u"{e\u0300^}");
    check(u"{\u1112\u1161^}", replace(1, 2, u"\u1162"), u"{\u1112\u1162^}");
    check(u"{e\u0301b^}", replace(1, 2, u""), u"{e^b}");
    check(u"{ae\u0301^}", replace(1, 2, u"o"), u"{ao\u0301^}"); // the caret goes to the end of the cluster
    check(u"{a\U0001F469^}", replace(2, 3, u"x"), u"{ax^}");    // never half of a surrogate pair
    check(
        u"W({ab^})",
        [](const EditContext& context) { // and no more than it was asked to
            return insertText(context, u"x", TextRange{{{2}, 0}, {{2}, 2}});
        },
        u"W({x^})");
}

TEST_CASE("keystrokes become one undo step") {
    Editor editor(parse(u"{}").document, [] { return std::chrono::steady_clock::time_point(); });
    for (const char16_t key : std::u16string_view(u"word"))
        REQUIRE(editor.run(insertText(editor.context(), std::u16string(1, key))).ok());
    CHECK(print(editor.document(), editor.selection()) == "{word^}");
    CHECK(editor.undoLabel() == UndoLabel::Typing);
    REQUIRE(editor.undo());
    CHECK(print(editor.document(), editor.selection()) == "{^}");
    CHECK_FALSE(editor.undo());

    REQUIRE(editor.redo());
    REQUIRE(editor.run(backspace(editor.context())).ok());
    CHECK(editor.undoLabel() == UndoLabel::Deletion);
    REQUIRE(editor.run(splitParagraph(editor.context())).ok());
    CHECK(editor.undoLabel() == UndoLabel::ParagraphSplit);
}

TEST_CASE("a field marker never gives its look to text") {
    check(u"{[<1*b*>1]c}", type(u"x"), u"{*x^*c}");
    check(u"{[<1>1]*c*}", type(u"x"), u"{*x^c*}"); // nothing else is selected: like new text
    check(u"{*b*<1^>1}", type(u"x"), u"{*b*<1*x^*>1}");
    check(u"{*_b_*<1>1^}", type(u"x"), u"{*_b_*<1>1x^}"); // beyond the marker is a link
    check(u"{<1^>1*b*}", type(u"x"), u"{<1*x^*>1*b*}");   // only markers before it: like the text after
    check(u"{*<1>1*^}", type(u"x"), u"{*<1>1*x^}");       // only markers: like the mark
    check(u"{<1>1^}b", type(u"x"), u"{<1>1*x^*}b");
}

// --- Enter

TEST_CASE("Enter copies the properties and leaves the original mark on the second half") {
    check(u"c{ab^cd}", enter, u"c{ab} c{^cd}");
    check(u"c{ab^cd}S", enter, u"c{ab} c{^cd}S");
    check(u"{a^b}+", enter, u"{a} {^b}+");
    check(u"{a^b}b", enter, u"{a}b {^b}b");
    check(u"{^ab}", enter, u"{} {^ab}");
    check(u"H{a^b}", enter, u"H{a} H{^b}");
    check(u"T({a^b}|{c}) {}", enter, u"T({a} {^b}|{c}) {}");
    check(u"F({a} {b^c}S) {}", enter, u"F({a} {b} {^c}S) {}");
    check(u"{*a^b*}", enter, u"{*a*} {^*b*}");
}

TEST_CASE("Enter at the end of a paragraph starts one in the next style") {
    check(u"Hc{ab^}", enter, u"Hc{ab} N{^}"); // no direct formatting
    check(u"H{ab^}S", enter, u"H{ab} N{^}S");
    check(u"H{ab^}b", enter, u"H{ab}b N{^}");
    check(u"H{^}", enter, u"H{} N{^}");
    check(u"Qc{ab^}", enter, u"Qc{ab} Qc{^}"); // its own next style
    check(u"c{ab^}", enter, u"c{ab} c{^}");    // a style that names none
}

TEST_CASE("after Enter at the end of a paragraph typing goes on as it would have there") {
    check(u"{a*b*^}", enter, u"{a*b*} {^}b");
    check(u"{a*b*^}S", enter, u"{a*b*} {^}Sb");
    check(u"{a^}b", enter, u"{a}b {^}");
    check(u"{^}b", enter, u"{}b {^}b");
    check(u"{a*_b_*^}", enter, u"{a*_b_*} {^}");
    check(u"{*a[b*]}", enter, u"{*a*} {^}b");
    check(u"H{*a*^}", enter, u"H{*a*} N{^}"); // but not in another style
}

TEST_CASE("after Enter over a selection typing goes on as it would have over that") {
    check(u"{[*ab*]}", enter, u"{} {^}b");
    check(u"{a[*b*]}", enter, u"{a} {^}b");
    check(u"{*a*[b]}", enter, u"{*a*} {^}");
    check(u"{a[*b*} {c]}", enter, u"{a} {^}b");
    check(u"{[_a_*b*]}", enter, u"{} {^}b");
    check(u"H{[*ab*]}", enter, u"H{} N{^}");     // not in another style
    check(u"{(a[*b*]c)}", enter, u"{(a*~^*c)}"); // a line break looks like that as well
    const Command enterAndType = [](const EditContext& context) {
        Editor editor(context.document);
        REQUIRE(editor.setSelection(context.selection).ok());
        REQUIRE(editor.run(splitParagraph(editor.context())).ok());
        CHECK(print(editor.document(), editor.selection()) == "{} {^}b");
        REQUIRE(editor.run(insertText(editor.context(), u"x")).ok());
        CHECK(print(editor.document(), editor.selection()) == "{} {*x*^}b");
        return Transaction{};
    };
    check(u"{[*ab*]}", enterAndType, u"{[*ab*]}");
}

TEST_CASE("Enter before nothing but field markers is at the end of the paragraph") {
    check(u"H{<1=1a^>1}", enter, u"H{<1=1a>1} N{^}");
    check(u"{<1=1*a*^>1}", enter, u"{<1=1*a*>1} {^}b");
    check(u"H{<1^=1} {a>1}", enter, u"H{<1=1} N{^} {a>1}");
    check(u"H{a^<1} {b>1}", enter, u"H{a} N{^<1} {b>1}"); // a field that starts there stays behind the caret
    check(u"H{<1a^>1<2} {>2}", enter, u"H{<1a>1} N{^<2} {>2}");
    check(u"H{<1a^>1b}", enter, u"H{<1a} H{^>1b}");
    check(u"H{<1a^(>1<2)} {>2}", enter, u"H{<1a(>1<2)} N{^} {>2}"); // never inside a content control
    check(u"H{<1a^>1}S", enter, u"H{<1a>1} N{^}S");
}

TEST_CASE("Enter continues a list, and in an empty item goes up a level or ends it") {
    check(u"n1l1{a^}", enter, u"n1l1{a} n1l1{^}");
    check(u"n1{a} n1l1{^} n1{b}", enter, u"n1{a} n1l0{^} n1{b}");
    check(u"n1{a} n1l0{^} n1{b}", enter, u"n1{a} {^} n1{b}");
    check(u"Ll2{^}", enter, u"Ln1l1{^}");
    check(u"L{^}", enter, u"Ln0{^}");
    check(u"n1{[ab]}", enter, u"n1{} n1{^}"); // it was not empty
}

TEST_CASE("Enter inside an inline content control is a line break") {
    check(u"{a(b^c)d}", enter, u"{a(b~^c)d}");
    check(u"{a(b[x]c)d}", enter, u"{a(b~^c)d}");
    check(u"{a(^bc)d}", enter, u"{a} {(^bc)d}");
    check(u"{a(bc^)d}", enter, u"{a(bc)} {^d}");
}

TEST_CASE("Enter replaces the selection") {
    check(u"{a[b]c}", enter, u"{a} {^c}");
    check(u"{a[b} {c]d}", enter, u"{a} {^d}");
    check(u"{a[b} T({c]d}) {}", enter, u"{a} {^} T({d}) {}");
}

} // namespace de::test::text_commands
