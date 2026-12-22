#include "core/commands/format.h"
#include "core/commands/resolve_revisions.h"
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

const RunPropsPatch makeBold = RunPropsPatch().set(&RunProps::bold, true);

// Selects the text and makes it bold.
Transaction formatted(Editor& editor, Position from, Position to) {
    REQUIRE(editor.setSelection({from, to}).ok());
    return applyRunProps(editor.context(), makeBold);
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

} // namespace de::test::fields
