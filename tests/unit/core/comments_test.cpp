#include "core/commands/comments.h"

#include "core/commands/text.h"
#include "core/model/validate.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Comment threads (SPEC 6.2, 6.1).
namespace de::test::comments {

namespace {

constexpr std::chrono::sys_days today{std::chrono::year{2026} / 12 / 22};

// An editor with an author at noon. run() checks that undo and redo work.
struct Desk {
    explicit Desk(const Document& start, Position from, Position to)
        : editor(
              start, [] { return std::chrono::steady_clock::time_point(); },
              [] { return today + std::chrono::hours(12); }) {
        editor.setAuthor(u"Ann");
        REQUIRE(editor.setSelection({from, to}).ok());
    }

    const Document& document() const { return editor.document(); }
    const CommentTable& table() const { return *document().comments; }

    void run(const Result<Transaction>& result, UndoLabel label) {
        INFO((result ? std::string() : result.error().message));
        REQUIRE(result);
        REQUIRE(!result.value().steps.empty());
        const Document before = document();
        const Selection selection = editor.selection();
        REQUIRE(editor.run(result.value()).ok());
        CHECK(editor.undoLabel() == label);
        const Document after = document();
        CHECK(validate(after).empty());
        REQUIRE(editor.undo());
        CHECK(document() == before);
        CHECK(editor.selection() == selection);
        REQUIRE(editor.redo());
        CHECK(document() == after);
    }
    void add(const std::u16string& text = u"text") {
        run(addComment(editor.context(), text, u"A"), UndoLabel::AddComment);
    }
    void reply(std::uint64_t to, const std::u16string& text = u"reply") {
        run(replyToComment(editor.context(), {to}, text, u"A"), UndoLabel::ReplyToComment);
    }
    void remove(std::uint64_t id) { run(deleteComment(editor.context(), {id}), UndoLabel::DeleteComment); }
    // The text of a comment, with a line for each paragraph.
    std::u16string text(std::uint64_t id) const {
        const Comment* comment = table().find({id});
        REQUIRE(comment);
        std::u16string result;
        for (const Block& block : document().stories->find(comment->story)->blocks)
            result += std::get<Ref<Paragraph>>(block)->text + u"|";
        return result;
    }
    std::vector<std::uint64_t> ids() const {
        std::vector<std::uint64_t> result;
        for (const Comment& comment : table().all())
            result.push_back(comment.id.value);
        return result;
    }

    Editor editor;
};
using Ids = std::vector<std::uint64_t>;

// The text of the only anchor's paragraph within it.
std::optional<std::u16string> commentedAt(const Document& start, std::uint32_t caret) {
    Desk desk(start, {{1}, caret}, {{1}, caret});
    const Result<Transaction> result = addComment(desk.editor.context(), u"", u"");
    if (!result)
        return {};
    desk.run(result, UndoLabel::AddComment);
    const Anchor anchor = desk.document().anchors->at(0).anchor;
    CHECK(anchor.start.block == anchor.end.block);
    return paragraphsOf(desk.document())
        .at(anchor.start.block)
        ->text.substr(anchor.start.offset, anchor.end.offset - anchor.start.offset);
}

} // namespace

TEST_CASE("a comment has its author, time and text, and an anchor over the selection", "[comments]") {
    Desk desk(builtIn(p(u"one two"), table(row(cell(p(u"in a cell")), cell(p(u"x")))), p(u"end")), {{7}, 1},
              {{1}, 4});
    desk.editor.setTracking(true);
    const Selection selection = desk.editor.selection();
    desk.run(addComment(desk.editor.context(), u"First\r\nsecond\u0001", u"A\u0001B"), UndoLabel::AddComment);
    REQUIRE(desk.ids() == Ids{1});
    Comment expected;
    expected.id = {1};
    expected.author = u"Ann";
    expected.initials = u"A\uFFFDB";
    expected.dateText = "2026-12-22T12:00:00Z";
    expected.story = {2};
    CHECK(desk.table().all().front() == expected);
    CHECK(desk.text(1) == u"First|second\uFFFD|");
    const Paragraph& first = get<Paragraph>(desk.document().stories->find({2})->blocks, 0);
    CHECK(first.props->style == "CommentText");
    CHECK(!first.mark.marks);
    REQUIRE(desk.document().anchors->size() == 1);
    const AnchorRecord record = desk.document().anchors->at(0);
    CHECK(record.anchor.kind == AnchorKind::CommentRange);
    CHECK(record.anchor.start == Position{{1}, 4});
    CHECK(record.anchor.end == Position{{7}, 1});
    CHECK(record.payload->comment == CommentId{1});
    CHECK(desk.editor.selection() == selection);
}

TEST_CASE("without a selection a comment is on the word at the caret", "[comments]") {
    const Document words = doc(p(u"one  two, x"));
    for (const std::uint32_t caret : {0U, 1U, 3U})
        CHECK(commentedAt(words, caret) == u"one");
    CHECK(commentedAt(words, 4) == std::nullopt);
    for (const std::uint32_t caret : {5U, 7U})
        CHECK(commentedAt(words, caret) == u"two");
    CHECK(commentedAt(words, 8) == u",");
    CHECK(commentedAt(words, 11) == u"x");
    CHECK(commentedAt(doc(p()), 0) == std::nullopt);
    CHECK(commentedAt(doc(p(u" \t\n")), 1) == std::nullopt);
    for (const char16_t* blanks :
         {u"\n\n", u"\u00A0\u00A0", u"\u3000\u3000", u"\u2000\u2000", u"\u200A\u200A"})
        CHECK(commentedAt(doc(p(blanks)), 1) == std::nullopt);
    CHECK(commentedAt(doc(p({r(u"a "), obj(Image{})})), 2) == u"\uFFFC");
    CHECK(commentedAt(doc(p({deleted(r(u"gone"))})), 2) == u"gone");
    const auto marker = [](MarkerRole role) { return obj(OpaqueInline{emptyOf<OpaqueXml>(), role, {1}}); };
    const Document field = doc(p({marker(MarkerRole::FieldBegin), marker(MarkerRole::FieldSeparate), r(u"a"),
                                  marker(MarkerRole::FieldEnd)}));
    CHECK(commentedAt(field, 0) == u"a");
    CHECK(commentedAt(field, 4) == u"a");
}

TEST_CASE("only the body and notes can have comments", "[comments]") {
    for (const StoryKind kind :
         {StoryKind::Header, StoryKind::Footer, StoryKind::Comment, StoryKind::Footnote}) {
        Desk desk(doc(p(u"a"), story(kind, p(u"word"))), {{2}, 0}, {{2}, 4});
        CHECK(addComment(desk.editor.context(), u"x", u"").ok() == (kind == StoryKind::Footnote));
    }
}

TEST_CASE("every reply belongs to the thread of the root", "[comments]") {
    Desk desk(doc(p(u"word")), {{1}, 0}, {{1}, 4});
    desk.add();
    desk.reply(1, u"to the root");
    desk.reply(2, u"to a reply\nin two lines");
    REQUIRE(desk.ids() == Ids{1, 2, 3});
    CHECK(!desk.table().find({1})->parent);
    CHECK(desk.table().find({2})->parent == CommentId{1});
    CHECK(desk.table().find({3})->parent == CommentId{1});
    CHECK(desk.text(3) == u"to a reply|in two lines|");
    CHECK(desk.document().anchors->size() == 1);

    // Resolving any of them resolves the root.
    desk.run(resolveComment(desk.editor.context(), {3}), UndoLabel::ResolveComment);
    CHECK(desk.table().find({1})->resolved);
    CHECK(!desk.table().find({3})->resolved);
    CHECK(resolveComment(desk.editor.context(), {1}).value().steps.empty());
    desk.run(resolveComment(desk.editor.context(), {1}, false), UndoLabel::ReopenComment);
    CHECK(!desk.table().find({1})->resolved);
}

TEST_CASE("deleting a reply takes only that, deleting the root all", "[comments]") {
    Desk desk(doc(p(u"a word")), {{1}, 2}, {{1}, 6});
    desk.add();
    desk.add(u"another");
    desk.reply(1);
    desk.reply(1);
    const Selection selection = desk.editor.selection();
    desk.remove(3);
    CHECK(desk.editor.selection() == selection);
    CHECK(desk.ids() == Ids{1, 2, 4});
    CHECK(desk.document().stories->all().size() == 4);

    // From inside a reply the caret goes to the commented text.
    const BlockId inside =
        blockId(desk.document().stories->find(desk.table().find({4})->story)->blocks.front());
    REQUIRE(desk.editor.setSelection({{inside, 1}, {inside, 2}}).ok());
    desk.remove(1);
    CHECK(desk.ids() == Ids{2});
    CHECK(desk.document().stories->all().size() == 2);
    REQUIRE(desk.document().anchors->size() == 1);
    CHECK(desk.document().anchors->at(0).payload->comment == CommentId{2});
    CHECK(desk.editor.selection() == Selection{{{1}, 2}, {{1}, 2}});
    CHECK(!deleteComment(desk.editor.context(), {1}));
}

TEST_CASE("deleting commented text removes the thread, and undo restores it with its replies", "[comments]") {
    Desk desk(doc(p(u"some words"), table(row(cell(p(u"cell")))), p(u"end")), {{1}, 5}, {{6}, 1});
    desk.add();
    desk.reply(1);
    const Document before = desk.document();
    REQUIRE(desk.editor.setSelection({{{1}, 2}, {{6}, 2}}).ok());
    desk.run(deleteSelection(desk.editor.context(), DeleteUnit::GraphemeBefore), UndoLabel::Deletion);
    CHECK(desk.document().anchors->size() == 0);
    CHECK(desk.document().comments == before.comments); // kept for undo, but not shown
    CHECK(!replyToComment(desk.editor.context(), {1}, u"x", u""));
    CHECK(!resolveComment(desk.editor.context(), {2}));
    CHECK(!deleteComment(desk.editor.context(), {2}));
    REQUIRE(desk.editor.undo());
    CHECK(desk.document() == before);
    desk.reply(2);
}

TEST_CASE("comments of a damaged file", "[comments]") {
    Document document = doc(p(u"word"), story(StoryKind::Comment, p(u"shared")));
    std::vector<Comment> all;
    const auto add = [&all](std::uint64_t id, std::optional<CommentId> parent) {
        Comment comment;
        comment.id = {id};
        comment.parent = parent;
        comment.story = {2};
        all.push_back(std::move(comment));
    };
    add(1, {});
    add(2, CommentId{1});
    add(3, CommentId{2}); // a reply to a reply
    add(4, CommentId{5}); // a circle
    add(5, CommentId{4});
    add(6, {});
    document.comments = ref(CommentTable(all));
    for (const std::uint64_t thread : {1ULL, 1ULL, 4ULL, 6ULL}) // the first one twice
        document = withAnchor(document, {{1}, 0}, {{1}, 4}, {{}, {}, {thread}}, AnchorKind::CommentRange);
    REQUIRE(validate(document).empty());

    Desk desk(document, {{1}, 0}, {{1}, 0});
    desk.remove(2);
    CHECK(desk.table().find({3})->parent == CommentId{1});
    CHECK(desk.document().stories->find({2})); // others use it
    desk.remove(1);
    CHECK(desk.ids() == Ids{4, 5, 6});
    CHECK(desk.document().anchors->size() == 2);
    desk.reply(4);
    CHECK(desk.table().find({7})->parent == CommentId{4});
    desk.remove(4);
    CHECK(!desk.table().find({4}));
    desk.remove(6);
    CHECK(desk.document().anchors->size() == 0);
}

TEST_CASE("threads of a damaged file have one root, and an anchor on a reply shows them", "[comments]") {
    Document document = doc(p(u"word"), story(StoryKind::Comment, p(u"shared")));
    std::vector<Comment> all;
    for (const auto& [id, parent] : {std::pair{1ULL, 3ULL}, std::pair{2ULL, 3ULL}, std::pair{3ULL, 2ULL}}) {
        Comment comment;
        comment.id = {id};
        comment.parent = CommentId{parent};
        comment.story = {2};
        all.push_back(std::move(comment));
    }
    document.comments = ref(CommentTable(all));
    document = withAnchor(document, {{1}, 0}, {{1}, 4}, {{}, {}, {3}}, AnchorKind::CommentRange);
    Desk desk(document, {{1}, 0}, {{1}, 0});
    desk.remove(3); // the lowest one in the circle is the root
    CHECK(desk.ids() == Ids{1, 2});
    CHECK(desk.table().find({1})->parent == CommentId{2});
    CHECK(!desk.table().find({2})->parent);
    CHECK(desk.document().anchors->at(0).payload->comment == CommentId{2});
    desk.remove(2);
    CHECK(desk.ids().empty());
}

} // namespace de::test::comments
