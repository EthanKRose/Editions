#include "core/edit/editor.h"

#include "core/model/validate.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace de;
using namespace de::test;
using namespace std::chrono_literals;

namespace {

using Time = std::chrono::steady_clock::time_point;

Document twoParagraphs() { return doc(p(u"hello"), p(u"world")); } // blocks 1 and 2

Selection caret(std::uint64_t block, std::uint32_t offset) { return {{{block}, offset}, {{block}, offset}}; }

// One editor with a clock that the test sets, and what a command would do.
struct Session {
    explicit Session(Document initial = twoParagraphs())
        : editor(std::move(initial), [time = now] { return *time; }) {}

    // Inserts at the caret, as one keystroke unless the text is longer.
    Result<void> insert(const std::u16string& text, CoalesceKey key, RunProps props = {}) {
        const Position at = editor.selection().head;
        const UndoLabel label = key == CoalesceKey::Typing ? UndoLabel::Typing : UndoLabel::Edit;
        return editor.run({{ReplaceText{at.block, at.offset, at.offset, slice({r(text, std::move(props))})}},
                           {},
                           label,
                           key});
    }
    void type(const std::u16string& text) {
        for (const char16_t unit : text) {
            *now += 100ms;
            REQUIRE(insert(std::u16string(1, unit), CoalesceKey::Typing).ok());
        }
    }
    void edit(int times) {
        for (int i = 0; i < times; ++i)
            REQUIRE(insert(u"e", CoalesceKey::None).ok());
    }
    void save() { editor.markSaved(editor.takeSaveSnapshot().state); }
    std::u16string text(std::size_t index = 0) const {
        return get<Paragraph>(body(editor.document()), index).text;
    }
    // Undoes and redoes everything, leaving it as it was, and returns how many steps there are.
    int steps() {
        int count = 0;
        while (editor.undo())
            ++count;
        for (int i = 0; i < count; ++i)
            REQUIRE(editor.redo());
        return count;
    }

    std::shared_ptr<Time> now = std::make_shared<Time>();
    Editor editor;
};

bool sameRoot(const Document& a, const Document& b) {
    return a.stories == b.stories && a.styles == b.styles && a.numbering == b.numbering &&
           a.anchors == b.anchors && a.comments == b.comments && a.settings == b.settings &&
           a.finalSection == b.finalSection;
}

} // namespace

TEST_CASE("a new editor is unmodified, has nothing to undo and its caret at the start of the body") {
    Session s(doc(table(row(cell(p(u"in a cell")))), p()));
    CHECK_FALSE(s.editor.isModified());
    CHECK_FALSE(s.editor.undo());
    CHECK_FALSE(s.editor.redo());
    CHECK_FALSE(s.editor.undoLabel().has_value());
    CHECK_FALSE(s.editor.redoLabel().has_value());
    CHECK(s.editor.selection() == caret(4, 0));
}

TEST_CASE("undo and redo return the document, the selection, the labels and the very nodes") {
    Session s(doc(p(u"hello"), p(u"world"), p(u"untouched")));
    const Document initial = s.editor.document();
    REQUIRE(s.editor.setSelection(caret(1, 5)).ok());
    s.edit(1);
    REQUIRE(s.editor.setSelection({{{2}, 0}, {{2}, 3}}).ok());
    s.type(u"x");
    const Document last = s.editor.document();
    CHECK(s.editor.undoLabel() == UndoLabel::Typing);

    REQUIRE(s.editor.undo());
    CHECK(s.editor.selection() == Selection{{{2}, 0}, {{2}, 3}});
    CHECK(s.editor.undoLabel() == UndoLabel::Edit);
    CHECK(s.editor.redoLabel() == UndoLabel::Typing);
    REQUIRE(s.editor.undo());
    CHECK(s.editor.selection() == caret(1, 5));
    CHECK(s.editor.document() == initial);
    CHECK(&get<Paragraph>(body(s.editor.document()), 2) == &get<Paragraph>(body(initial), 2));
    CHECK_FALSE(s.editor.isModified());
    CHECK_FALSE(s.editor.undo());
    CHECK(s.editor.redoLabel() == UndoLabel::Edit);

    REQUIRE(s.editor.redo());
    CHECK(s.editor.selection() == caret(1, 6));
    REQUIRE(s.editor.redo());
    CHECK(s.editor.selection() == Selection{{{2}, 0}, {{2}, 4}}); // the head moved behind the insertion
    CHECK(s.editor.document() == last);
    CHECK_FALSE(s.editor.redo());
}

TEST_CASE("a new edit drops what could be redone") {
    Session s;
    s.edit(2);
    REQUIRE(s.editor.undo());
    s.edit(1);
    CHECK_FALSE(s.editor.redo());
    CHECK_FALSE(s.editor.redoLabel().has_value());
    CHECK(s.steps() == 2);
}

TEST_CASE("after undo and other edits the document differs from the saved one, whatever the history length") {
    Session s;
    s.edit(5);
    s.save();
    CHECK_FALSE(s.editor.isModified());
    REQUIRE(s.editor.undo());
    REQUIRE(s.editor.undo());
    s.edit(2);
    CHECK(s.editor.isModified());
    CHECK(s.steps() == 5);
}

TEST_CASE("typing right after a save does not merge into the saved step") {
    Session s;
    s.type(u"abc");
    s.save();
    s.type(u"def");
    CHECK(s.editor.isModified());
    REQUIRE(s.editor.undo());
    CHECK_FALSE(s.editor.isModified());
    CHECK(s.text() == u"abchello");
}

TEST_CASE("redoing a merged typing step comes back to the state that was saved") {
    Session s;
    s.type(u"ab");
    s.save();
    REQUIRE(s.editor.undo());
    CHECK(s.editor.isModified());
    REQUIRE(s.editor.redo());
    CHECK_FALSE(s.editor.isModified());
}

TEST_CASE("edits between taking a snapshot and reporting it saved leave the document modified") {
    Session s;
    s.type(u"a");
    const SaveSnapshot snapshot = s.editor.takeSaveSnapshot();
    CHECK(snapshot.document == s.editor.document());
    s.type(u"b");
    s.editor.markSaved(snapshot.state);
    CHECK(s.editor.isModified());
    REQUIRE(s.editor.undo());
    CHECK_FALSE(s.editor.isModified());

    // A saved state that left the history: modified, whatever is undone or redone now.
    s.editor.markSaved(snapshot.state);
    REQUIRE(s.editor.undo());
    s.edit(1);
    CHECK(s.editor.isModified());
    REQUIRE(s.editor.undo());
    CHECK(s.editor.isModified());
    CHECK(s.editor.takeSaveSnapshot().state != snapshot.state);
}

TEST_CASE("a transaction that fails changes nothing") {
    Session s;
    s.type(u"ab");
    REQUIRE(s.editor.undo());
    s.type(u"c");
    s.save();
    REQUIRE(s.editor.undo());
    int told = 0;
    const Subscription watch = s.editor.onChange([&told](const Change&) { ++told; });

    const Document before = s.editor.document();
    const Selection selection = s.editor.selection();
    const ReplaceText good{{1}, 0, 0, slice({r(u"good")})};
    Transaction failing;
    ErrorCode code = ErrorCode::InvalidArgument;
    SECTION("the second step fails") { failing.steps = {good, ReplaceText{{99}, 0, 0, {}}}; }
    SECTION("the result breaks a rule") { // the body would end with a table
        failing.steps = {good, ReplaceChildren{StoryId{1}, 2, 0, std::vector<Block>{block([] {
                                                   Table t = table(row(cell(p())));
                                                   t.id = {10};
                                                   Row only = *t.rows[0];
                                                   only.id = {11};
                                                   Cell one = *only.cells[0];
                                                   one.id = {12};
                                                   Paragraph inside = get<Paragraph>(one.children, 0);
                                                   inside.id = {13};
                                                   one.children = blocks(inside);
                                                   only.cells = {ref(one)};
                                                   t.rows = {ref(only)};
                                                   return t;
                                               }())}}};
    }
    SECTION("the given selection does not exist") {
        failing.steps = {good};
        failing.selectionAfter = caret(1, 100);
    }
    SECTION("a selection without steps does not exist") { failing.selectionAfter = caret(99, 0); }

    const Result<void> result = s.editor.run(failing);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == code);
    CHECK_FALSE(result.error().message.empty());
    CHECK(sameRoot(s.editor.document(), before));
    CHECK(s.editor.selection() == selection);
    CHECK_FALSE(s.editor.isModified() == false); // the saved state is the undone one
    CHECK(told == 0);
    CHECK(s.editor.redoLabel() == UndoLabel::Typing);
    REQUIRE(s.editor.redo());
    CHECK_FALSE(s.editor.isModified());
}

TEST_CASE("running out of memory is reported and changes nothing, coalescing included") {
    auto fail = std::make_shared<bool>(false);
    Editor editor(twoParagraphs(), [fail] {
        if (*fail)
            throw std::bad_alloc();
        return Time{};
    });
    const auto type = [&editor](std::uint32_t at) {
        return editor.run(
            {{ReplaceText{{1}, at, at, slice({r(u"a")})}}, {}, UndoLabel::Typing, CoalesceKey::Typing});
    };
    REQUIRE(type(0).ok());
    const Document before = editor.document();
    *fail = true;
    const Result<void> result = type(1);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == ErrorCode::OutOfMemory);
    CHECK(sameRoot(editor.document(), before));
    CHECK(editor.selection() == caret(1, 1));
    *fail = false;
    REQUIRE(type(1).ok());
    REQUIRE(editor.undo()); // one step for both keystrokes
    CHECK_FALSE(editor.undo());
}

TEST_CASE("a transaction without steps only sets the selection") {
    Session s;
    s.edit(1);
    REQUIRE(s.editor.undo());
    int told = 0;
    const Subscription watch = s.editor.onChange([&told](const Change&) { ++told; });
    REQUIRE(s.editor.run({}).ok());
    REQUIRE(s.editor.run({{}, caret(2, 2)}).ok());
    CHECK(s.editor.selection() == caret(2, 2));
    CHECK_FALSE(s.editor.isModified());
    CHECK_FALSE(s.editor.undo());
    CHECK(s.editor.redoLabel() == UndoLabel::Edit);
    CHECK(told == 0);
}

TEST_CASE("without a selection of its own a transaction moves the selection with the text") {
    Session s(doc(p(u"hello"), p(u"world"), story(StoryKind::Header, p(u"header"))));
    REQUIRE(s.editor.setSelection({{{1}, 2}, {{2}, 0}}).ok());
    REQUIRE(s.editor.run({{ReplaceText{{1}, 2, 2, slice({r(u"--")})}}, {}}).ok());
    CHECK(s.editor.selection() == Selection{{{1}, 4}, {{2}, 0}});

    REQUIRE(s.editor.run({{ReplaceText{{1}, 0, 0, slice({r(u"x")})}}, caret(2, 5)}).ok());
    CHECK(s.editor.selection() == caret(2, 5));

    // Its story goes: the position maps to no block.
    REQUIRE(s.editor.setSelection(caret(3, 4)).ok());
    REQUIRE(s.editor.run({{SetPart{RemoveStory{{2}}}}, {}}).ok());
    CHECK(s.editor.selection() == caret(1, 0));
    REQUIRE(s.editor.undo());
    CHECK(s.editor.selection() == caret(3, 4));
    REQUIRE(s.editor.redo());
    CHECK(s.editor.selection() == caret(1, 0));
}

TEST_CASE("a mapped selection never ends up inside a surrogate pair") {
    Session s(doc(p(u"abc"), p(u"x")));
    REQUIRE(s.editor.setSelection(caret(1, 1)).ok());
    // Rebuilt under the same ID, the offset would fall between the units of the pair.
    Paragraph rebuilt = p(u"\U0001F469");
    rebuilt.id = {1};
    REQUIRE(s.editor.run({{ReplaceChildren{StoryId{1}, 0, 1, std::vector<Block>{block(rebuilt)}}}, {}}).ok());
    CHECK(s.editor.selection() == caret(1, 0));
}

TEST_CASE("only a place in a paragraph can be selected") {
    Session s(doc(p(u"a\U0001F469b"), table(row(cell(p())))));
    for (const Position bad :
         {Position{{9}, 0}, Position{{1}, 5}, Position{{1}, 2}, Position{{2}, 0}, Position{}}) {
        INFO(bad.block.value << ", " << bad.offset);
        CHECK_FALSE(s.editor.setSelection({bad, {{1}, 0}}).ok());
        CHECK_FALSE(s.editor.setSelection({{{1}, 0}, bad}).ok());
        CHECK(s.editor.selection() == caret(1, 0));
    }
    CHECK(s.editor.setSelection({{{1}, 3}, {{5}, 0}}).ok());
    CHECK(s.editor.selection() == Selection{{{1}, 3}, {{5}, 0}});
}

TEST_CASE("typing is one undo step that returns the selection from before and after all of it") {
    Session s;
    REQUIRE(s.editor.setSelection(caret(1, 5)).ok());
    s.type(u"big  ");
    CHECK(s.text() == u"hellobig  ");
    REQUIRE(s.editor.undo());
    CHECK(s.text() == u"hello");
    CHECK(s.editor.selection() == caret(1, 5));
    CHECK_FALSE(s.editor.undo());
    REQUIRE(s.editor.redo());
    CHECK(s.text() == u"hellobig  ");
    CHECK(s.editor.selection() == caret(1, 10));
}

TEST_CASE("typing over a selection and on is one undo step") {
    Session s;
    REQUIRE(s.editor.setSelection({{{1}, 0}, {{1}, 5}}).ok());
    REQUIRE(s.editor
                .run({{ReplaceText{{1}, 0, 5, slice({r(u"H")})}},
                      caret(1, 1),
                      UndoLabel::Typing,
                      CoalesceKey::Typing})
                .ok());
    s.type(u"i");
    REQUIRE(s.editor.undo());
    CHECK(s.text() == u"hello");
    CHECK(s.editor.selection() == Selection{{{1}, 0}, {{1}, 5}});
    CHECK_FALSE(s.editor.undo());
}

TEST_CASE("typing starts a new undo step where SPEC 5.3 says so") {
    Session s;
    s.type(u"ab"); // one step at offsets 0 and 1
    int steps = 1;

    SECTION("a pause of just under a second does not") {
        *s.now += 899ms; // type() adds 100ms
        s.type(u"c");
    }
    SECTION("a pause of a second") {
        *s.now += 900ms;
        s.type(u"c");
        steps = 2;
    }
    SECTION("pauses are measured from the last keystroke, not the first") {
        for (int i = 0; i < 4; ++i) {
            *s.now += 500ms;
            s.type(u"c");
        }
    }
    SECTION("another paragraph") {
        REQUIRE(s.editor
                    .run({{ReplaceText{{2}, 2, 2, slice({r(u"c")})}},
                          caret(1, 2),
                          UndoLabel::Typing,
                          CoalesceKey::Typing})
                    .ok());
        steps = 2;
    }
    SECTION("not where the last insertion ended") {
        REQUIRE(s.editor
                    .run({{ReplaceText{{1}, 1, 1, slice({r(u"c")})}},
                          caret(1, 2),
                          UndoLabel::Typing,
                          CoalesceKey::Typing})
                    .ok());
        steps = 2;
    }
    SECTION("other attributes") {
        REQUIRE(s.insert(u"c", CoalesceKey::Typing, bold()).ok());
        steps = 2;
    }
    SECTION("the selection moved, even if it came back") {
        REQUIRE(s.editor.setSelection(caret(1, 0)).ok());
        REQUIRE(s.editor.setSelection(caret(1, 2)).ok());
        s.type(u"c");
        steps = 2;
    }
    SECTION("the selection moved by a transaction without steps") {
        REQUIRE(s.editor.run({{}, caret(1, 0)}).ok());
        REQUIRE(s.editor.run({{}, caret(1, 2)}).ok());
        s.type(u"c");
        steps = 2;
    }
    SECTION("setting the selection that is already there does not") {
        REQUIRE(s.editor.setSelection(caret(1, 2)).ok());
        s.type(u"c");
    }
    SECTION("a save snapshot") {
        REQUIRE(s.editor.takeSaveSnapshot().state != StateId{});
        s.type(u"c");
        steps = 2;
    }
    SECTION("an undo and redo") {
        REQUIRE(s.editor.undo());
        REQUIRE(s.editor.redo());
        s.type(u"c");
        steps = 2;
    }
    SECTION("an edit that is not typing, and typing after it") {
        s.edit(1);
        s.type(u"c");
        steps = 3;
    }
    SECTION("a typing transaction that replaces text") {
        REQUIRE(
            s.editor
                .run({{ReplaceText{{1}, 2, 3, slice({r(u"c")})}}, {}, UndoLabel::Typing, CoalesceKey::Typing})
                .ok());
        steps = 2;
    }
    SECTION("a typing transaction of two steps") {
        const ReplaceText one{{1}, 2, 2, slice({r(u"c")})};
        REQUIRE(s.editor.run({{one, one}, {}, UndoLabel::Typing, CoalesceKey::Typing}).ok());
        steps = 2;
    }
    CHECK(s.steps() == steps);
}

TEST_CASE("the first character after whitespace starts a new undo step") {
    for (const char16_t space : {u' ', u'\t', u'\n', u'\u3000'}) {
        std::u16string first = u"one";
        first.append(2, space);
        Session s;
        s.type(first);
        CHECK(s.steps() == 1);
        s.type(u"two");
        CHECK(s.steps() == 2);
        REQUIRE(s.editor.undo());
        first += u"hello";
        CHECK(s.text() == first);
    }
}

TEST_CASE("observers see each change once, with its mapping, and a consistent editor") {
    Session s;
    s.save();
    std::vector<Change> seen;
    const Subscription watch = s.editor.onChange([&](const Change& change) {
        CHECK(sameRoot(s.editor.document(), change.after));
        CHECK(s.editor.selection() == caret(1, s.editor.isModified() ? 2u : 0u));
        seen.push_back(change);
    });
    const Document before = s.editor.document();
    REQUIRE(s.insert(u"ab", CoalesceKey::None).ok());
    const Document after = s.editor.document();
    REQUIRE(s.editor.undo());
    REQUIRE(s.editor.redo());

    REQUIRE(seen.size() == 3);
    const std::vector<Document> befores{before, after, before}, afters{after, before, after};
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(seen[i].before == befores[i]);
        CHECK(seen[i].after == afters[i]);
    }
    CHECK(seen[0].mapping.map({{1}, 1}, Gravity::Before).pos == Position{{1}, 3});
    CHECK(seen[1].mapping.map({{1}, 3}, Gravity::Before).pos == Position{{1}, 1});
    CHECK(seen[2].mapping.map({{1}, 1}, Gravity::Before).pos == Position{{1}, 3});
}

TEST_CASE("the editor cannot be changed from inside a callback") {
    Session s;
    s.edit(2);
    REQUIRE(s.editor.undo());
    int told = 0;
    const Subscription watch = s.editor.onChange([&](const Change&) {
        ++told;
        const Document seen = s.editor.document();
        CHECK_FALSE(s.insert(u"x", CoalesceKey::None).ok());
        CHECK_FALSE(s.editor.run({}).ok());
        CHECK_FALSE(s.editor.undo());
        CHECK_FALSE(s.editor.redo());
        CHECK(sameRoot(s.editor.document(), seen));
    });
    s.edit(1);
    CHECK(told == 1);
    s.edit(1); // and it can be changed again afterwards
    CHECK(told == 2);
}

TEST_CASE("a subscription unsubscribes when destroyed, also from inside a callback") {
    Session s;
    int first = 0, second = 0, third = 0, late = 0;
    std::optional<Subscription> one, two, added;
    one = s.editor.onChange([&, count = std::make_shared<int>(0)](const Change&) {
        ++first;
        one.reset(); // itself
        two.reset(); // one that has not been told yet
        added = s.editor.onChange([&late](const Change&) { ++late; });
        CHECK(++*count == 1); // its captures are still there
    });
    two = s.editor.onChange([&second](const Change&) { ++second; });
    const Subscription kept = s.editor.onChange([&third](const Change&) { ++third; });
    s.edit(2);
    CHECK(first == 1);
    CHECK(second == 0);
    CHECK(third == 2);
    CHECK(late == 1); // registered during the first change: hears of the second one only

    REQUIRE(added.has_value());
    Subscription moved;
    if (added)
        moved = std::move(*added);
    added.reset();
    s.edit(1);
    CHECK(late == 2);
    moved = Subscription();
    s.edit(1);
    CHECK(late == 2);
}

TEST_CASE("a subscription may outlive the editor") {
    std::optional<Subscription> kept;
    {
        Editor editor(twoParagraphs());
        kept = editor.onChange([](const Change&) {});
    }
    kept.reset();
}

TEST_CASE("an observer that throws does not stop the change or the other observers") {
    Session s;
    int told = 0;
    const Subscription bad = s.editor.onChange([](const Change&) { throw std::runtime_error("observer"); });
    const Subscription good = s.editor.onChange([&told](const Change&) { ++told; });
    s.edit(1);
    CHECK(told == 1);
    CHECK(s.text() == u"ehello");
    CHECK(s.editor.undo());
    CHECK(told == 2);
}

TEST_CASE("new IDs are above everything in the initial document and are handed out once") {
    Paragraph text = p({r(u"a"), obj(OpaqueInline{emptyOf<OpaqueXml>(), MarkerRole::FieldBegin, {7}}),
                        obj(OpaqueInline{emptyOf<OpaqueXml>(), MarkerRole::FieldEnd, {7}})});
    Field field;
    Piece inside = obj(OpaqueInline{emptyOf<OpaqueXml>(), MarkerRole::FieldBegin, {8}});
    inside.run.marks = ref(RevisionMarks{ChangeMark{emptyOf<RevisionInfo>(), MoveId{3}}, {}, {}});
    field.cached = slice({inside, obj(OpaqueInline{emptyOf<OpaqueXml>(), MarkerRole::FieldEnd, {8}})});
    Paragraph withField = p({obj(field)});
    withField.mark.marks = ref(RevisionMarks{{}, ChangeMark{emptyOf<RevisionInfo>(), MoveId{4}}, {}});
    Row marked = row(cell(p()));
    marked.marks = ref(RevisionMarks{ChangeMark{emptyOf<RevisionInfo>(), MoveId{5}}, {}, {}});
    Cell inner = cell(p());
    inner.marks = ref(RevisionMarks{ChangeMark{emptyOf<RevisionInfo>(), MoveId{6}}, {}, {}});
    Document initial = doc(text, withField, table(marked, row(inner)), wrapper(p()), p(),
                           story(StoryKind::Comment, p(u"c")));
    // Blocks 1 to 13: the last is the paragraph of the comment's story.
    initial.anchors =
        ref(AnchorTable({{{{21}, AnchorKind::Bookmark, {{1}, 0}, {{1}, 0}}, emptyOf<AnchorPayload>()}}));
    Comment comment;
    comment.id = {31};
    comment.story = {2};
    initial.comments = ref(CommentTable({comment}));
    Numbering numbering;
    numbering.abstracts.push_back({{51}, {}, {}, {}, {}});
    numbering.instances.push_back({{41}, {51}, {}});
    initial.numbering = ref(numbering);

    REQUIRE(validate(initial).empty());
    Editor editor(initial);
    IdSource& ids = editor.context().ids;
    std::uint64_t highest = 0;
    eachNode(body(initial), [&highest](const auto& node) { highest = std::max(highest, node->id.value); });
    for (const auto& [id, node] : paragraphsOf(initial))
        highest = std::max(highest, id.value);
    CHECK(ids.next<BlockId>().value == highest + 1);
    CHECK(ids.next<BlockId>().value == highest + 2);
    CHECK(ids.next<StoryId>().value == 3);
    CHECK(ids.next<AnchorId>().value == 22);
    CHECK(ids.next<CommentId>().value == 32);
    CHECK(ids.next<PairId>().value == 9);
    CHECK(ids.next<MoveId>().value == 7);
    CHECK(ids.next<NumId>().value == 42);
    CHECK(ids.next<AbstractNumId>().value == 52);

    // Undo and failure give none of them back.
    REQUIRE(editor.run({{ReplaceText{{1}, 0, 0, slice({r(u"x")})}}, {}}).ok());
    REQUIRE(editor.undo());
    REQUIRE_FALSE(editor.run({{ReplaceText{{99}, 0, 0, {}}}, {}}).ok());
    CHECK(editor.context().ids.next<BlockId>().value == highest + 3);
}

TEST_CASE("a command reads the document, selection and settings through the context") {
    Session s;
    REQUIRE(s.editor.setSelection(caret(2, 1)).ok());
    CHECK_FALSE(s.editor.context().tracking);
    CHECK(s.editor.context().author.empty());
    s.editor.setTracking(true);
    s.editor.setAuthor(u"Ann\x01");
    const EditContext context = s.editor.context();
    CHECK(&context.document == &s.editor.document());
    CHECK(context.selection == caret(2, 1));
    CHECK(context.tracking);
    CHECK(context.author == u"Ann\uFFFD");
    *s.now += 5s;
    CHECK(context.clock() == *s.now);
    CHECK(s.editor.tracking());
    CHECK(s.editor.author() == u"Ann\uFFFD");
    CHECK_FALSE(s.editor.isModified());
    CHECK_FALSE(s.editor.undo());
}

TEST_CASE("applyToCopy gives what running the transaction would, and leaves the document alone") {
    const Document original = twoParagraphs();
    const Transaction transaction{
        {SplitParagraph{{1}, 2, {}, {}, {9}}, ReplaceText{{9}, 0, 0, slice({r(u"new ")})}}, {}};
    const Result<Document> copy = applyToCopy(original, transaction);
    REQUIRE(copy.ok());
    CHECK(original == twoParagraphs());
    Editor editor(original);
    REQUIRE(editor.run(transaction).ok());
    CHECK(copy.value() == editor.document());

    CHECK_FALSE(applyToCopy(original, {{ReplaceText{{99}, 0, 0, {}}}, {}}).ok());
    CHECK_FALSE(applyToCopy(original, {{ReplaceChildren{StoryId{1}, 0, 2, std::vector<Block>{}}}, {}}).ok());
    CHECK_FALSE(applyToCopy(original, {transaction.steps, caret(1, 50)}).ok());
    const Result<Document> same = applyToCopy(original, {});
    REQUIRE(same.ok());
    CHECK(sameRoot(same.value(), original));
}
