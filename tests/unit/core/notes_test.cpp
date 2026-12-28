#include "core/commands/notes.h"

#include "core/commands/find.h"
#include "core/commands/resolve_revisions.h"
#include "core/commands/slice.h"
#include "core/commands/tables.h"
#include "core/commands/text.h"
#include "core/model/validate.h"
#include "support/build.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Footnotes: a note is there as long as something refers to it.
namespace de::test::notes {

namespace {

struct Session {
    explicit Session(const Document& document, Selection selection = {}) : editor(document) {
        REQUIRE(validate(document).empty());
        select(selection);
        editor.setAuthor(u"Ann");
    }
    void select(Selection selection) {
        if (selection != Selection{})
            REQUIRE(editor.setSelection(selection).ok());
    }
    // As one step that can be undone and redone exactly.
    void run(const Result<Transaction>& transaction) {
        REQUIRE(transaction.ok());
        const Document before = editor.document();
        const Selection selection = editor.selection();
        const Result<void> done = editor.run(transaction.value());
        INFO((done ? std::string() : done.error().message));
        REQUIRE(done.ok());
        CHECK(validate(editor.document()).empty());
        if (transaction.value().steps.empty())
            return;
        const Document after = editor.document();
        const Selection now = editor.selection();
        REQUIRE(editor.undo());
        CHECK(editor.document() == before);
        CHECK(editor.selection() == selection);
        REQUIRE(editor.redo());
        CHECK(editor.document() == after);
        CHECK(editor.selection() == now);
    }
    // The text of each note, with its ID in front.
    std::vector<std::u16string> notes() const {
        std::vector<std::u16string> result;
        for (const Ref<Story>& story : editor.document().stories->all())
            if (story->kind == StoryKind::Footnote)
                result.push_back(static_cast<char16_t>(u'0' + story->id.value) +
                                 get<Paragraph>(story->blocks, 0).text);
        return result;
    }
    const Paragraph& paragraph(std::size_t index = 0) const {
        return get<Paragraph>(body(editor.document()), index);
    }

    Editor editor;
};

using Texts = std::vector<std::u16string>;

Selection over(std::uint64_t block, std::uint32_t from, std::uint32_t to) {
    return {{{block}, from}, {{block}, to}};
}
Selection between(Position from, Position to) { return {from, to}; }

Piece noted(std::uint64_t story) { return obj(NoteRef{{story}, false}); }
Transaction erased(const EditContext& context) { return deleteSelection(context, DeleteUnit::GraphemeAfter); }

// {ab#c}, and the note 2 with the text "note".
Document withNote() { return doc(p({r(u"ab"), noted(2), r(u"c")}), story(StoryKind::Footnote, p(u"note"))); }
constexpr std::uint64_t inNote = 2; // its paragraph there

Style named(StyleId id, std::u16string name, StyleKind kind) {
    Style style;
    style.id = std::move(id);
    style.name = std::move(name);
    style.kind = kind;
    return style;
}

} // namespace

TEST_CASE("a new footnote has a reference behind the selection and the caret in it") {
    for (const Selection selection : {over(1, 1, 1), over(1, 0, 1), over(1, 1, 0)}) {
        Session s(doc(p(u"ab")), selection);
        s.run(insertFootnote(s.editor.context()));
        CHECK(s.paragraph().text == u"a\uFFFCb");
        const NoteRef& reference = *std::get<Ref<NoteRef>>(s.paragraph().objects.at(0));
        const Ref<Story> note = s.editor.document().stories->find(reference.story);
        REQUIRE(note);
        CHECK(note->kind == StoryKind::Footnote);
        CHECK(note->hasNumber);
        CHECK(note->blocks.size() == 1);
        CHECK(get<Paragraph>(note->blocks, 0).text == u" ");
        const Position behind{get<Paragraph>(note->blocks, 0).id, 1};
        CHECK(s.editor.selection() == Selection{behind, behind});
        CHECK(s.editor.undoLabel() == UndoLabel::InsertFootnote);
        CHECK(referenceTo(s.editor.document(), reference.story) == Position{{1}, 1});
    }
}

TEST_CASE("the reference stays in the paragraph that is selected with its end") {
    Session s(doc(p(u"ab"), p(u"c")), between({{1}, 0}, {{2}, 0}));
    s.run(insertFootnote(s.editor.context()));
    CHECK(s.paragraph(0).text == u"ab\uFFFC");
    CHECK(s.paragraph(1).text == u"c");
}

TEST_CASE("a new note has the styles for notes, and is raised without them") {
    Document document = doc(p({r(u"ab", bold())}));
    Session plain(document, over(1, 2, 2));
    plain.run(insertFootnote(plain.editor.context()));
    CHECK(plain.paragraph().runs.at(1).props->verticalPosition == VerticalPosition::Superscript);
    CHECK(plain.paragraph().runs.at(1).props->bold == true);

    StyleSheet sheet = *document.styles;
    sheet.styles = {ref(named("N", u"Footnote Text", StyleKind::Paragraph)),
                    ref(named("R", u"footnote reference", StyleKind::Character))};
    document.styles = ref(std::move(sheet));
    Session s(document, over(1, 2, 2));
    s.run(insertFootnote(s.editor.context()));
    CHECK(s.paragraph().runs.at(1).props->style == StyleId("R"));
    CHECK_FALSE(s.paragraph().runs.at(1).props->verticalPosition);
    const Ref<Story> note =
        s.editor.document().stories->find(std::get<Ref<NoteRef>>(s.paragraph().objects.at(0))->story);
    CHECK(get<Paragraph>(note->blocks, 0).props->style == StyleId("N"));
}

TEST_CASE("a footnote can be in a table, but not in a header, note or comment") {
    Session s(doc(table(row(cell(p(u"a")))), p()), over(4, 1, 1));
    s.run(insertFootnote(s.editor.context()));
    CHECK(s.notes().size() == 1);
    for (const StoryKind kind :
         {StoryKind::Header, StoryKind::Footer, StoryKind::Footnote, StoryKind::Comment}) {
        Document document =
            doc(p({r(u"a"), noted(3)}), story(kind, p(u"b")), story(StoryKind::Footnote, p()));
        Session other(document, over(2, 1, 1));
        const Result<Transaction> refused = insertFootnote(other.editor.context());
        REQUIRE_FALSE(refused.ok());
        CHECK(refused.error().message ==
              "a footnote can only be in the text of the body, not in a header, footer, note or comment");
    }
}

TEST_CASE("with tracking on a footnote is a tracked insertion, and goes when that is rejected") {
    for (const Resolution resolution : {Resolution::Accept, Resolution::Reject}) {
        Session s(doc(p(u"ab")), over(1, 1, 1));
        const Document start = s.editor.document();
        s.editor.setTracking(true);
        s.run(insertFootnote(s.editor.context()));
        const Ref<RevisionMarks> marks = s.paragraph().runs.at(1).marks;
        REQUIRE(marks);
        CHECK(marks->inserted);
        s.run(resolveRevisions(s.editor.context(), {}, resolution));
        const bool isAccepted = resolution == Resolution::Accept;
        CHECK(s.notes().size() == (isAccepted ? 1 : 0));
        if (!isAccepted) {
            CHECK(s.editor.document() == start);
            CHECK(s.editor.selection() == over(1, 1, 1)); // the caret was in the note
        }
    }
}

TEST_CASE("a deleted reference takes its note, and undo brings both back") {
    Session s(withNote(), over(1, 2, 3));
    s.run(erased(s.editor.context()));
    CHECK(s.paragraph().text == u"abc");
    CHECK(s.notes().empty());
    REQUIRE(s.editor.undo());
    CHECK(s.notes() == Texts{u"2note"});
}

TEST_CASE("a note goes with paragraphs, cells, rows and tables, and with typing and pasting over it") {
    const auto left = [](const Document& document, Selection selection, const auto& command) {
        Session s(document, selection);
        s.run(command(s.editor.context()));
        return s.notes();
    };
    const Document paragraphs =
        doc(p(u"a"), p({r(u"b"), noted(2)}), p(u"c"), story(StoryKind::Footnote, p(u"x")));
    CHECK(left(paragraphs, between({{1}, 1}, {{3}, 0}), erased).empty());
    CHECK(left(paragraphs, over(2, 0, 2), [](const EditContext& context) {
              return insertText(context, u"y");
          }).empty());
    CHECK(left(paragraphs, over(2, 0, 2), [](const EditContext& context) {
              return pasteText(context, u"y\nz");
          }).empty());
    CHECK(left(paragraphs, over(2, 0, 1), erased) == Texts{u"2x"});

    // Paragraphs 4, 6, 9 and 11, with a note in the first and in the last.
    const Document cells =
        doc(table(row(cell(p({noted(2)})), cell(p())), row(cell(p()), cell(p({noted(3)})))), p(u"end"),
            story(StoryKind::Footnote, p(u"x")), story(StoryKind::Footnote, p(u"y")));
    CHECK(left(cells, between({{4}, 0}, {{6}, 0}), erased) == Texts{u"3y"});
    CHECK(left(cells, over(4, 0, 0), deleteRows) == Texts{u"3y"});
    CHECK(left(cells, over(4, 0, 0), deleteColumns) == Texts{u"3y"});
    CHECK(left(cells, between({{4}, 0}, {{12}, 1}), erased).empty());
    CHECK(left(cells, between({{4}, 0}, {{11}, 0}), deleteRows).empty());
}

TEST_CASE("a note that something else still refers to stays") {
    Session s(doc(p({r(u"a"), noted(2), r(u"b"), noted(2)}), story(StoryKind::Footnote, p(u"x"))),
              over(1, 1, 2));
    s.run(erased(s.editor.context()));
    CHECK(s.notes() == Texts{u"2x"});
    s.select(over(1, 2, 3));
    s.run(erased(s.editor.context()));
    CHECK(s.notes().empty());
}

TEST_CASE("a tracked deletion keeps the note until it is accepted") {
    for (const Resolution resolution : {Resolution::Accept, Resolution::Reject}) {
        Session s(withNote(), over(1, 1, 3));
        const Document start = s.editor.document();
        s.editor.setTracking(true);
        s.run(erased(s.editor.context()));
        CHECK(s.notes() == Texts{u"2note"});
        s.select(over(inNote, 2, 2));
        s.run(resolveRevisions(s.editor.context(), {}, resolution));
        if (resolution == Resolution::Accept) {
            CHECK(s.notes().empty());
            CHECK(s.editor.selection() == over(1, 1, 1));
        } else {
            CHECK(s.editor.document() == start);
        }
    }
}

TEST_CASE("a note is deleted from inside it and beside its reference") {
    for (const Selection selection : {over(inNote, 2, 2), over(1, 2, 2), over(1, 3, 3), over(1, 2, 3)}) {
        Session s(withNote(), selection);
        s.run(deleteFootnote(s.editor.context()));
        CHECK(s.paragraph().text == u"abc");
        CHECK(s.notes().empty());
        CHECK(s.editor.selection() == over(1, 2, 2));
        CHECK(s.editor.undoLabel() == UndoLabel::DeleteFootnote);
    }
    for (const Selection selection : {over(1, 0, 0), over(1, 1, 3), over(1, 1, 1)}) {
        Session s(withNote(), selection);
        const Result<Transaction> refused = deleteFootnote(s.editor.context());
        REQUIRE_FALSE(refused.ok());
        CHECK(refused.error().message == "there is no footnote here");
    }
}

TEST_CASE("with tracking on a note is deleted by marking its reference") {
    Session s(withNote(), over(inNote, 1, 1));
    s.editor.setTracking(true);
    s.run(deleteFootnote(s.editor.context()));
    CHECK(s.paragraph().text == u"ab\uFFFCc");
    CHECK(s.paragraph().runs.at(1).marks->deleted);
    CHECK(s.notes() == Texts{u"2note"});
    CHECK(s.editor.selection().head.block == BlockId{1});
}

TEST_CASE("a note that is cut and pasted twice is there twice") {
    Session s(withNote(), over(1, 1, 3));
    const Slice slice = copySlice(s.editor.document(), s.editor.selection());
    s.run(erased(s.editor.context()));
    CHECK(s.notes().empty());
    for (const std::size_t count : {1U, 2U}) {
        DropReport dropped;
        s.run(pasteSlice(s.editor.context(), slice, &dropped));
        CHECK(dropped.empty());
        CHECK(s.notes().size() == count);
    }
}

TEST_CASE(
    "text of a note with a deleted reference is not found, and one that is replaced keeps its reference") {
    Session s(doc(p({r(u"cat"), noted(2)}), story(StoryKind::Footnote, p(u"cat"))), over(1, 3, 4));
    CHECK(findAll(s.editor.document(), {u"cat"}).size() == 2);
    s.run(replaceAll(s.editor.context(), {u"cat"}, u"dog"));
    CHECK(s.notes() == Texts{u"2dog"});
    s.editor.setTracking(true);
    s.select(over(1, 3, 4));
    s.run(erased(s.editor.context()));
    CHECK(findAll(s.editor.document(), {u"dog"}).size() == 1);
}

} // namespace de::test::notes
