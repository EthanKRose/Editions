#include "core/commands/fields.h"

#include "core/commands/format.h"
#include "core/commands/resolve_revisions.h"
#include "core/derived/outline.h"
#include "core/model/validate.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Commands on fields (SPEC 4.6), and what formatting does to them.
namespace de::test::fields {

namespace {

const Field& fieldAt(const Document& document, std::uint64_t block, std::size_t object = 0) {
    return *std::get<Ref<Field>>(paragraphsOf(document).at({block})->objects.at(object));
}

// Selects the text and makes it bold.
Transaction formatted(Editor& editor, Position from, Position to) {
    REQUIRE(editor.setSelection({from, to}).ok());
    return applyRunProps(editor.context(), RunPropsPatch().set(&RunProps::bold, true));
}

Piece insertedBy(const std::u16string& author, Piece piece) {
    RevisionMarks marks;
    marks.inserted = ChangeMark{ref(RevisionInfo{author, "2026"}), {}};
    piece.run.marks = ref(std::move(marks));
    return piece;
}

} // namespace

TEST_CASE("formatting a field formats its saved result as well", "[fields]") {
    Field inner;
    inner.spec.kind = FieldKind::Page;
    inner.cached = slice({r(u"7")});
    Field outer = inner;
    outer.cached = slice({r(u"a", only(&RunProps::italic, true)), r(u"b"), r(u"c", bold()), obj(inner)});
    const Document start = doc(p({r(u"x"), obj(outer), r(u"y"), obj(outer)}));
    RunProps both = bold();
    both.italic = true;
    Field innerAfter = inner;
    innerAfter.cached = slice({r(u"7", bold())});
    Piece innerPiece = obj(innerAfter);
    innerPiece.run.props = ref(bold());
    const InlineSlice after = slice({r(u"a", both), r(u"bc", bold()), innerPiece});

    Editor editor(start);
    REQUIRE(editor.run(formatted(editor, {{1}, 0}, {{1}, 2})).ok());
    CHECK(fieldAt(editor.document(), 1).cached == after);
    CHECK(fieldAt(editor.document(), 1, 1).cached == outer.cached); // not selected
    const Document changed = editor.document();
    CHECK(formatted(editor, {{1}, 0}, {{1}, 2}).steps.empty()); // again
    CHECK(formatted(editor, {{1}, 0}, {{1}, 1}).steps.empty()); // only what is before it
    REQUIRE(editor.undo());
    CHECK(editor.document() == start);
    REQUIRE(editor.redo());
    CHECK(editor.document() == changed);

    // Also if the place of the field looks right already.
    Piece odd = obj(inner);
    odd.run.props = ref(bold());
    Editor other(doc(p({odd})));
    REQUIRE(other.run(formatted(other, {{1}, 0}, {{1}, 1})).ok());
    CHECK(fieldAt(other.document(), 1).cached == innerAfter.cached);
}

TEST_CASE("only fields in the selection are formatted, at any depth", "[fields]") {
    Field inner;
    inner.cached = slice({r(u"7")});
    Piece bright = obj(inner);
    bright.run.props = ref(bold());
    Field outer;
    outer.cached = slice({bright});
    Editor editor(doc(p({r(u"x"), obj(outer)})));
    REQUIRE(editor.run(formatted(editor, {{1}, 0}, {{1}, 1})).ok());
    CHECK(fieldAt(editor.document(), 1) == outer);
    REQUIRE(editor.run(formatted(editor, {{1}, 1}, {{1}, 2})).ok());
    const auto& changed = std::get<Ref<Field>>(fieldAt(editor.document(), 1).cached.objects.front());
    CHECK(changed->cached == slice({r(u"7", bold())}));
}

TEST_CASE("a saved result records its formatting like other text", "[fields]") {
    Field mixed;
    mixed.cached = slice({r(u"a"), insertedBy(u"Ann", r(u"b")), insertedBy(u"Bo", r(u"c"))});
    const Document start = doc(p({obj(mixed)}));
    Editor editor(start);
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    REQUIRE(editor.run(formatted(editor, {{1}, 0}, {{1}, 1})).ok());
    const std::vector<Run>& runs = fieldAt(editor.document(), 1).cached.runs;
    REQUIRE(runs.size() == 3);
    CHECK(runs[0].marks->formatted->old == mixed.cached.runs[0].props);
    CHECK(!runs[1].marks->formatted); // mine
    CHECK(runs[2].marks->formatted);
    CHECK(runs[2].marks->inserted);

    const RevisionFilter formatting{{}, {}, RevisionKind::Formatting};
    REQUIRE(editor.run(resolveRevisions(editor.context(), formatting, Resolution::Reject)).ok());
    const InlineSlice rejected =
        slice({r(u"a"), insertedBy(u"Ann", r(u"b", bold())), insertedBy(u"Bo", r(u"c"))});
    CHECK(fieldAt(editor.document(), 1).cached == rejected);
}

TEST_CASE("the saved result of a field that I inserted needs no record", "[fields]") {
    Editor editor(doc(p({insertedBy(u"Ann", seq())})));
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    REQUIRE(editor.run(formatted(editor, {{1}, 0}, {{1}, 1})).ok());
    CHECK(fieldAt(editor.document(), 1).cached == slice({r(u"9", bold())}));
}

// --- insertField

TEST_CASE("a field takes the place of the selection and looks like it", "[fields]") {
    const FieldSpec spec{FieldKind::Page, u" PAGE ", {}, false};
    Editor editor(doc(p({r(u"a"), r(u"bcd", bold()), r(u"e")})));
    REQUIRE(editor.setSelection({{{1}, 4}, {{1}, 2}}).ok());
    REQUIRE(editor.run(insertField(editor.context(), spec, u"1\r\n2").value()).ok());
    Field expected;
    expected.spec = spec;
    expected.cached = slice({r(u"1\n2", bold())});
    Piece piece = obj(expected);
    piece.run.props = ref(bold());
    CHECK(editor.document() == doc(p({r(u"a"), r(u"b", bold()), piece, r(u"e")})));
    CHECK(editor.selection() == Selection{{{1}, 3}, {{1}, 3}});
    CHECK(editor.undoLabel() == UndoLabel::InsertField);
    REQUIRE(editor.undo());
    CHECK(editor.document() == doc(p({r(u"a"), r(u"bcd", bold()), r(u"e")})));

    // As chosen for the next text, over paragraphs, and without a saved result.
    Editor other(doc(p(u"ab"), p(u"cd")));
    REQUIRE(other.run(applyRunProps(other.context(), RunPropsPatch().set(&RunProps::bold, true))).ok());
    REQUIRE(other.run(insertField(other.context(), spec).value()).ok());
    CHECK(paragraphsOf(other.document()).at({1})->runs.front().props->bold == true);
    CHECK(fieldAt(other.document(), 1).cached.runs.empty());
    REQUIRE(other.setSelection({{{1}, 2}, {{2}, 1}}).ok());
    REQUIRE(other.run(insertField(other.context(), spec).value()).ok());
    CHECK(paragraphsOf(other.document()).size() == 1);
    CHECK(paragraphsOf(other.document()).at({1})->text == u"\uFFFCa\uFFFCd");
}

TEST_CASE("a field over all of a story leaves one paragraph", "[fields]") {
    Editor editor(doc(p(u"a"), wrapper(p(u"b")), p(u"c")));
    REQUIRE(editor.setSelection({{{1}, 0}, {{4}, 1}}).ok());
    REQUIRE(editor.run(insertField(editor.context(), {FieldKind::Page, u"PAGE", {}, false}).value()).ok());
    CHECK(body(editor.document()).size() == 1);
}

TEST_CASE("a tracked field is inserted text", "[fields]") {
    const Document start = doc(p(u"abc"));
    Editor editor(start);
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    REQUIRE(editor.setSelection({{{1}, 1}, {{1}, 2}}).ok());
    const FieldSpec spec{FieldKind::Seq, u"SEQ Figure", u"Figure", false};
    REQUIRE(editor.run(insertField(editor.context(), spec, u"1").value()).ok());
    const Ref<Paragraph> tracked = paragraphsOf(editor.document()).at({1});
    CHECK(tracked->text == u"ab\uFFFCc");
    CHECK(tracked->runs.at(1).marks->deleted);
    CHECK(tracked->runs.at(2).marks->inserted);
    CHECK(!fieldAt(editor.document(), 1).cached.runs.front().marks);
    REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Reject)).ok());
    CHECK(editor.document() == start);
    REQUIRE(editor.undo());
    REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
    CHECK(paragraphsOf(editor.document()).at({1})->text == u"a\uFFFCc");
}

TEST_CASE("a contents list or a field without an instruction is refused", "[fields]") {
    Editor editor(doc(p(u"a")));
    CHECK(!insertField(editor.context(), {FieldKind::Toc, u"TOC", {}, false}));
    for (const char16_t* nothing : {u"", u" ", u"\t", u"\n", u"\u00A0", u" \t\n\u00A0 ", u"\\"})
        CHECK(!insertField(editor.context(), {FieldKind::Page, nothing, {}, false}));
    CHECK(insertField(editor.context(), {FieldKind::Page, u"\tPAGE", {}, false}));
    CHECK(insertField(editor.context(), {FieldKind::Unknown, u"\\h", {}, false}));
    // Characters that no document may hold.
    const auto odd =
        insertField(editor.context(), {FieldKind::Unknown, u"A\u0001", u"\uFFFC", false}, u"\u0002");
    REQUIRE(odd);
    CHECK(validate(applyToCopy(editor.document(), odd.value()).value()).empty());
}

} // namespace de::test::fields
