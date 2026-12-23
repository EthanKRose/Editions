#include "core/commands/accept_changes.h"
#include "core/commands/slice.h"
#include "core/commands/text.h"
#include "core/derived/field_values.h"

#include "core/base/document_limits.h"
#include "core/edit/block_path.h"
#include "core/style/resolver.h"
#include "support/everything.h"
#include "support/slices.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// What a slice carries, and what a paste does with styles, lists, notes, comments and bookmarks. The rules
// for text and structure are in paste_test.cpp.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::slices {

namespace {

Selection all(const Document& document) {
    std::vector<Ref<Paragraph>> paragraphs;
    eachNode(body(document), [&paragraphs]([[maybe_unused]] const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
            paragraphs.push_back(node);
    });
    return {{paragraphs.front()->id, 0},
            {paragraphs.back()->id, static_cast<std::uint32_t>(paragraphs.back()->text.size())}};
}
Slice copyAll(const Document& document) { return copySlice(document, all(document)); }

// Pastes at the end of the body, checks each step and undo, and returns the new document.
Document pasted(const Document& target, const Slice& slice, const DropReport& expected = {}) {
    REQUIRE(validate(target).empty());
    Editor editor(target);
    const Position end = all(target).head;
    REQUIRE(editor.setSelection({end, end}).ok());
    DropReport dropped;
    const Result<Transaction> transaction = pasteSlice(editor.context(), slice, &dropped);
    INFO((transaction ? std::string() : transaction.error().message));
    REQUIRE(transaction.ok());
    CHECK(dropped == expected);
    CHECK(obeysRule1(target, transaction.value().steps));
    const Result<void> done = editor.run(transaction.value());
    INFO((done ? std::string() : done.error().message));
    REQUIRE(done.ok());
    const Document result = editor.document();
    CHECK(validate(result).empty());
    REQUIRE(editor.undo());
    CHECK(editor.document() == target);
    CHECK_FALSE(editor.undo()); // it was one step
    REQUIRE(editor.redo());
    CHECK(editor.document() == result);
    return result;
}

// The error of a paste into an empty document, also if only the Editor finds it. Nothing if it works.
std::optional<Error> refusal(const Slice& slice, const Document& target = doc(p())) {
    Editor editor(target);
    const Result<Transaction> transaction = pasteSlice(editor.context(), slice);
    if (!transaction)
        return transaction.error();
    const Result<void> done = editor.run(transaction.value());
    return done ? std::nullopt : std::optional(done.error());
}

const Paragraph& lastOf(const Document& document) {
    return get<Paragraph>(body(document), body(document).size() - 1);
}

Style style(StyleId id, StyleKind kind, std::u16string name, std::optional<StyleId> basedOn = {}) {
    Style result;
    result.id = std::move(id);
    result.kind = kind;
    result.name = std::move(name);
    result.basedOn = std::move(basedOn);
    return result;
}

Document withStyles(Document document, const std::vector<Style>& styles) {
    StyleSheet sheet;
    for (const Style& each : styles)
        sheet.styles.push_back(ref(each));
    document.styles = ref(std::move(sheet));
    return document;
}

Paragraph styled(std::u16string text, StyleId id) {
    Paragraph result = p(std::move(text));
    result.props = ref(only(&ParagraphProps::style, std::move(id)));
    return result;
}

const Style& styleNamed(const Document& document, std::u16string_view name) {
    const auto& styles = document.styles->styles;
    const auto found = std::ranges::find(styles, name, [](const auto& each) { return each->name; });
    REQUIRE(found != styles.end());
    return **found;
}

std::size_t count(const Document& document, StoryKind kind) {
    return static_cast<std::size_t>(std::ranges::count_if(
        document.stories->all(), [kind](const Ref<Story>& each) { return each->kind == kind; }));
}

Document withThread(Document document, Position start, Position end) {
    Comment root;
    root.id = {1};
    root.author = u"Ann";
    root.story = {11};
    root.docxId = "7";
    root.docxParagraphId = "7";
    root.docxDurableId = "7";
    Comment reply = root;
    reply.id = {2};
    reply.parent = CommentId{1};
    reply.story = {12};
    Comment other = root; // of another thread, which has no anchor
    other.id = {3};
    other.story = {13};
    std::uint64_t id = 900;
    for (const Comment& each : {root, reply, other}) {
        Paragraph text = p(u"comment " + std::u16string(1, static_cast<char16_t>(u'0' + each.id.value)));
        text.id = {++id};
        document = withStory(document, {each.story, StoryKind::Comment, blocks(text), {}});
    }
    document.comments = ref(CommentTable({root, reply, other}));
    AnchorPayload payload;
    payload.comment = {1};
    return withAnchor(document, AnchorKind::CommentRange, 50, start, end, payload);
}

} // namespace

// --- Copying

TEST_CASE("a slice shares nodes, and outlives and does not keep the document") {
    std::weak_ptr<const Story> story;
    std::weak_ptr<const Paragraph> outside;
    Slice slice;
    {
        const Document document = parse(u"{a} {b} {c} {d}").document;
        story = document.stories->body();
        outside = std::get<Ref<Paragraph>>(body(document).at(0));
        slice = copySlice(document, {{{2}, 0}, {{4}, 1}});
        CHECK(sameNode(body(slice.content).at(0), body(document).at(1)));
        CHECK(sameNode(body(slice.content).at(1), body(document).at(2)));
        CHECK(slice.content.styles == document.styles);
        CHECK(slice.content.id == document.id);
        CHECK(copySlice(document, {{{2}, 0}, {{4}, 1}}).content == slice.content);
        CHECK(copySlice(document, {{{4}, 1}, {{2}, 0}}).content == slice.content);
    }
    CHECK(story.expired());
    CHECK(outside.expired());
    CHECK(print(slice.content, {}) == "{b} {c} {d}");
}

TEST_CASE("a slice knows whether its end was selected, and whether it is all text of a paragraph") {
    const auto ends = [](std::u16string_view source) {
        const Slice slice = copied(source);
        return (slice.isAllText ? "all " : "") + print(slice.content, {}) + (slice.openEnd ? "" : "]");
    };
    CHECK(ends(u"{[ab]}") == "all {ab}");
    CHECK(ends(u"{[a]b}") == "{a}");
    CHECK(ends(u"{a[b]}") == "{b}");
    CHECK(ends(u"{[ab} {c]d}") == "{ab} {c}");
    CHECK(ends(u"{a[b} {]cd}") == "{b}]");
    CHECK(ends(u"{[ab} {]cd}") == "{ab}]");
    CHECK(ends(u"{ab[} {cd]}") == "{} {cd}");
    CHECK(ends(u"{a[b} T({c]}) {}") == "{b} T({c})]");
    CHECK(ends(u"T({[b}) {c]}") == "T({b}) {c}");
    CHECK(copied(u"{a^b}").isEmpty());
    CHECK(Slice().isEmpty());

    // Paragraphs of which the end is deleted are one.
    Paragraph first = p(u"ab");
    first.mark.marks = ref(RevisionMarks{{}, ChangeMark{ref(RevisionInfo{u"Ann", {}}), {}}, {}});
    const Document document = doc(first, p(u"cd"));
    CHECK(copySlice(document, {{{1}, 0}, {{2}, 2}}).isAllText);
    CHECK_FALSE(copySlice(document, {{{1}, 1}, {{2}, 2}}).isAllText);
    CHECK_FALSE(copySlice(document, {{{1}, 0}, {{2}, 1}}).isAllText);
}

TEST_CASE("tracked deletions are left out of a slice, and all records of changes") {
    const auto info = ref(RevisionInfo{u"Ann", "2026"});
    const auto gone = ref(RevisionMarks{{}, ChangeMark{info, {}}, {}});
    const auto added = ref(RevisionMarks{ChangeMark{info, {}}, {}, {}});
    Piece deleted = r(u"xyz");
    deleted.run.marks = gone;
    Piece inserted = r(u"b");
    inserted.run.marks = added;
    Paragraph joined = p({r(u"a"), deleted, inserted});
    joined.mark.marks = gone;
    joined.propsChange = ref(PropsChange<ParagraphProps>{info, ref(ParagraphProps{})});
    Row lostRow = row(cell(p(u"lost")), cell(p()));
    lostRow.marks = gone;
    Row wideRow = row(cell(p(u"d")), cell(p(u"lost")));
    Cell lostCell = *wideRow.cells[1];
    lostCell.marks = gone;
    wideRow.cells[1] = ref(lostCell);
    Row onlyRow = row(cell(p(u"lost")));
    onlyRow.marks = gone;
    Paragraph beforeTable = p(u"e");
    beforeTable.mark.marks = gone;
    const Document document =
        doc(joined, p(u"c"), table(lostRow, wideRow), beforeTable, table(onlyRow), p({deleted, r(u"f")}));
    REQUIRE(validate(document).empty());
    // "yz" ... of the first paragraph on; a bookmark over deleted text only is lost with it.
    Document marked = withBookmark(document, 1, {{1}, 2}, {{1}, 3}, u"deleted");
    marked = withBookmark(marked, 2, {{1}, 3}, {{2}, 1}, u"rest");
    const Slice slice = copySlice(marked, {{{1}, 0}, all(document).head});
    CHECK(print(slice.content, {}) == "{abc} T({d}) {ef}");
    const Table& left = get<Table>(body(slice.content), 1);
    CHECK_FALSE(left.rows[0]->cells[0]->props->gridSpan); // the second column goes with all of its cells
    CHECK_FALSE(get<Paragraph>(body(slice.content), 0).propsChange);
    REQUIRE(slice.content.anchors->size() == 1);
    CHECK(slice.content.anchors->anchors()[0].start == Position{{1}, 1});
    CHECK(slice.content.anchors->anchors()[0].end == Position{{1}, 3});

    Field field;
    field.cached = test::slice({r(u"1"), deleted, inserted});
    const Slice saved = copyAll(doc(p({obj(field)})));
    const auto& copy = std::get<Ref<Field>>(get<Paragraph>(body(saved.content), 0).objects[0]);
    CHECK(copy->cached == test::slice({r(u"1b")}));
}

TEST_CASE("a table in a slice may have marks on cells that reach out of its grid") {
    Table odd = table(row(cell(p(u"a")), cell(p(u"b"))), row(cell(p(u"c"))));
    Row first = *odd.rows[0];
    Cell wide = *first.cells[1];
    wide.props = ref(only(&CellProps::gridSpan, 9U));
    wide.marks = ref(RevisionMarks{{}, ChangeMark{ref(RevisionInfo{u"Ann", {}}), {}}, {}});
    first.cells[1] = ref(wide);
    odd.rows[0] = ref(first);
    odd.grid.resize(1);
    Document content = doc(odd, p());
    acceptChanges(content);
    CHECK(print(content, {}) == "T({a} / {c}) {}");
    CHECK(validate(content).empty());
}

TEST_CASE("deleted text goes at once as it would go piece by piece") {
    const auto gone = ref(RevisionMarks{{}, ChangeMark{ref(RevisionInfo{u"Ann", {}}), {}}, {}});
    constexpr std::uint32_t firstSeed = 20261222;
    std::size_t removed = 0;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 200; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const auto pick = [&random](std::uint32_t count) {
            return static_cast<std::uint32_t>(random() % count);
        };
        std::vector<Paragraph> paragraphs;
        for (int i = 0; i < 2; ++i) {
            Paragraph text = p();
            for (std::uint32_t left = pick(12); left > 0; --left) {
                Run run;
                if (pick(2) == 0)
                    run.marks = gone;
                if (pick(3) == 0)
                    run.props = ref(bold());
                const bool isObject = pick(4) == 0;
                const std::u16string letters(1 + pick(3), static_cast<char16_t>(u'a' + left));
                run.end = static_cast<std::uint32_t>(isObject ? 1 : letters.size());
                text.text += isObject ? std::u16string(1, objectCharacter) : letters;
                if (isObject)
                    text.objects.emplace_back(ref(Break{}));
                appendRuns(text.runs, {run});
            }
            paragraphs.push_back(text);
        }
        Document document = doc(paragraphs[0], paragraphs[1], p(u"end"));
        const Document& now = document;
        for (std::uint64_t id = 1; id <= 8; ++id) {
            const auto kind = std::array{AnchorKind::Bookmark, AnchorKind::OpaqueRange}[pick(2)];
            const std::uint32_t first = pick(2);
            const std::uint32_t last = first + pick(2 - first);
            const auto length = [&](std::uint32_t index) {
                return static_cast<std::uint32_t>(get<Paragraph>(body(now), index).text.size());
            };
            Position start{{first + 1}, pick(length(first) + 1)};
            Position end{{last + 1}, pick(length(last) + 1)};
            if (first == last && start.offset > end.offset)
                std::swap(start, end);
            AnchorPayload payload;
            payload.name = u"b" + std::u16string(1, static_cast<char16_t>(u'0' + id));
            payload.xml = emptyOf<OpaqueXml>();
            document = withAnchor(document, kind, id, start, end, payload);
        }
        Document piecewise = document;
        for (std::uint64_t id = 1; id <= 2; ++id) {
            const Paragraph old = get<Paragraph>(body(document), static_cast<std::size_t>(id - 1));
            for (std::size_t i = old.runs.size(); i-- > 0;)
                if (old.runs[i].marks)
                    REQUIRE(applyStep(piecewise,
                                      ReplaceText{{id}, i > 0 ? old.runs[i - 1].end : 0, old.runs[i].end})
                                .ok());
        }
        const Slice slice = copyAll(document);
        REQUIRE(slice.content == copyAll(piecewise).content);
        removed += document.anchors->size() - slice.content.anchors->size();
    }
    CHECK(removed > 20);
}

TEST_CASE("a merge of which the first row is not copied starts in the slice") {
    const auto merge = [](Cell each, VerticalMerge kind) {
        each.props = ref(only(&CellProps::verticalMerge, kind));
        return each;
    };
    const Document document = doc(table(row(merge(cell(p(u"a")), VerticalMerge::Start), cell(p(u"b"))),
                                        row(merge(cell(p(u"c")), VerticalMerge::Continue), cell(p(u"d"))),
                                        row(merge(cell(p(u"e")), VerticalMerge::Continue), cell(p(u"f")))),
                                  p(u"g"));
    const Paragraphs paragraphs = paragraphsOf(document);
    const auto start =
        std::ranges::find_if(paragraphs, [](const auto& each) { return each.second->text == u"d"; });
    const Slice slice = copySlice(document, {{start->first, 0}, all(document).head});
    CHECK(validate(slice.content).empty());
    const Document result = pasted(doc(p()), slice);
    CHECK(print(result, {}) == "T({} | {d} / {e} | {f}) {g}");
}

// --- Everything at once

TEST_CASE("a document with every kind of node can be pasted into itself and into another") {
    const Document document = everything();
    const Slice slice = copyAll(document);
    const Document twice = pasted(document, slice, {{Dropped::Bookmark, 1}});
    CHECK(body(twice).size() == 2 * body(document).size() - 1); // it ended with an empty paragraph
    pasted(twice, slice, {{Dropped::Bookmark, 1}});
    pasted(twice, copyAll(twice), {{Dropped::Bookmark, 1}});
}

// --- IDs of its own for each paste

TEST_CASE("each paste has its own notes, without the number they had in the file") {
    Document document = parse(u"{a#b}").document;
    Story note = *document.stories->find({2});
    note.docxId = "4";
    note.blocks = blocks([] {
        Paragraph text = p(u"text");
        text.id = {700};
        return text;
    }());
    document = withBookmark(withStory(document, note), 1, {{700}, 1}, {{700}, 2}, u"in the note");
    const Slice slice = copyAll(document);
    CHECK(slice.content.stories->all().size() == 2);
    const Document once = pasted(doc(p()), slice);
    const Document twice = pasted(once, slice, {{Dropped::Bookmark, 1}});
    REQUIRE(count(twice, StoryKind::Footnote) == 2);
    for (const Ref<Story>& each : twice.stories->all())
        if (each->kind == StoryKind::Footnote) {
            CHECK(each->docxId.empty());
            CHECK(get<Paragraph>(each->blocks, 0).text == u"text");
        }
    CHECK(once.anchors->size() == 1);
    CHECK(pasted(document, slice, {{Dropped::Bookmark, 1}}).stories->all().size() == 3);
}

TEST_CASE("a comment is copied as a new thread with its replies") {
    const Document document = withThread(parse(u"{abcd}").document, {{1}, 1}, {{1}, 3});
    const Slice slice = copySlice(document, {{{1}, 1}, {{1}, 3}});
    CHECK(slice.content.comments->all().size() == 2);
    for (const Document& target : {document, Document(doc(p()))}) {
        const Document result = pasted(target, slice);
        const std::size_t old = target.comments->all().size();
        REQUIRE(result.comments->all().size() == old + 2);
        const Comment& root = result.comments->all()[old];
        const Comment& reply = result.comments->all()[old + 1];
        CHECK(root.author == u"Ann");
        CHECK_FALSE(root.parent);
        CHECK(reply.parent == root.id);
        CHECK((root.docxId + root.docxParagraphId + reply.docxDurableId).empty());
        CHECK(get<Paragraph>(result.stories->find(root.story)->blocks, 0).text == u"comment 1");
        CHECK(get<Paragraph>(result.stories->find(reply.story)->blocks, 0).text == u"comment 2");
        const AnchorRecord range = result.anchors->at(result.anchors->size() - 1);
        CHECK(range.payload->comment == root.id);
        CHECK(range.anchor.end.offset - range.anchor.start.offset == 2);
        CHECK(range.anchor.end.block == lastOf(result).id);
    }
    CHECK(copySlice(document, {{{1}, 0}, {{1}, 2}}).content.anchors->size() == 0); // only a part of it
    CHECK(copySlice(document, {{{1}, 0}, {{1}, 2}}).content.comments->all().empty());
}

TEST_CASE("a comment is pasted only where one may be") {
    const Slice slice = copyAll(withThread(parse(u"{abcd}").document, {{1}, 1}, {{1}, 3}));
    for (const StoryKind kind :
         {StoryKind::Body, StoryKind::Footnote, StoryKind::Header, StoryKind::Footer, StoryKind::Comment}) {
        INFO("story kind " << static_cast<int>(kind));
        const Document target = kind == StoryKind::Body ? doc(p()) : doc(p(), story(kind, p()));
        const StoryId storyId{kind == StoryKind::Body ? 1U : 2U};
        const BlockId place = get<Paragraph>(target.stories->find(storyId)->blocks, 0).id;
        for (const Slice& each : {slice, from(target, slice)}) {
            Editor editor(target);
            REQUIRE(editor.setSelection({{place, 0}, {place, 0}}).ok());
            DropReport dropped;
            const Result<Transaction> transaction = pasteSlice(editor.context(), each, &dropped);
            REQUIRE(transaction.ok());
            REQUIRE(editor.run(transaction.value()).ok());
            const Document& result = editor.document();
            const bool isAllowed = kind == StoryKind::Body || kind == StoryKind::Footnote;
            CHECK(dropped == (isAllowed ? DropReport{} : DropReport{{Dropped::Comment, 1}}));
            CHECK(result.anchors->size() == (isAllowed ? 1U : 0U));
            CHECK(result.comments->all().size() == (isAllowed ? 2U : 0U));
            CHECK(result.stories->all().size() == target.stories->all().size() + (isAllowed ? 2U : 0U));
            CHECK(get<Paragraph>(result.stories->find(storyId)->blocks, 0).text ==
                  u"abcd"); // no text is lost
        }
    }
}

TEST_CASE("a comment in a story that comes with a paste stays in a note, but not in a comment") {
    // The body has a note and a thread, and there is one more thread in each of these.
    Document document = withThread(parse(u"{a#b}").document, {{1}, 0}, {{1}, 1});
    const auto add = [&document](std::uint64_t id, Position start) {
        Comment comment;
        comment.id = {id};
        comment.story = {id + 10};
        Paragraph text = p(u"more");
        text.id = {id + 1000};
        document = withStory(document, {comment.story, StoryKind::Comment, blocks(text), {}});
        const auto old = document.comments->all();
        std::vector<Comment> comments(old.begin(), old.end());
        comments.push_back(comment);
        document.comments = ref(CommentTable(std::move(comments)));
        AnchorPayload payload;
        payload.comment = comment.id;
        document = withAnchor(document, AnchorKind::CommentRange, id + 50, start,
                              {start.block, start.offset + 1}, payload);
    };
    add(4, {get<Paragraph>(document.stories->find({2})->blocks, 0).id, 0});
    add(5, {get<Paragraph>(document.stories->find({11})->blocks, 0).id, 0});
    REQUIRE(validate(document).empty());
    const Document result = pasted(doc(p()), copyAll(document), {{Dropped::Comment, 1}});
    CHECK(result.comments->all().size() == 3); // the thread with its reply, and the one in the note
    CHECK(count(result, StoryKind::Comment) == 3);
    CHECK(result.anchors->size() == 2);
}

TEST_CASE("a bookmark is pasted if it was copied whole and its name is free") {
    const Document document = withBookmark(parse(u"{abcd} {ef}").document, 1, {{1}, 2}, {{2}, 1}, u"here");
    const Slice slice = copySlice(document, {{{1}, 1}, {{2}, 1}});
    const Document result = pasted(parse(u"{x}").document, slice);
    REQUIRE(result.anchors->size() == 1);
    CHECK(result.anchors->payload(0)->name == u"here");
    CHECK(result.anchors->anchors()[0].start == Position{{1}, 2}); // {xb[cd} {e]}
    CHECK(result.anchors->anchors()[0].end == Position{lastOf(result).id, 1});
    CHECK(pasted(result, slice, {{Dropped::Bookmark, 1}}).anchors->size() == 1);
    CHECK(copySlice(document, {{{1}, 3}, {{2}, 2}}).content.anchors->size() == 0);

    // Over itself: the old one goes first.
    for (const Selection& chosen : {Selection{{{1}, 1}, {{2}, 1}}, Selection{{{1}, 1}, {{2}, 2}}}) {
        Editor editor(document);
        REQUIRE(editor.setSelection(chosen).ok());
        REQUIRE(editor.run(pasteSlice(editor.context(), copySlice(document, chosen)).value()).ok());
        REQUIRE(editor.document().anchors->size() == 1);
        CHECK(editor.document().anchors->payload(0)->name == u"here");
    }
}

TEST_CASE("anchors stay where they were when a deleted field takes markers before them") {
    const Document source = withBookmark(parse(u"{abc}").document, 1, {{1}, 1}, {{1}, 2}, u"b");
    const Marked target = parse(u"{<1x[y>1z]}");
    Editor editor(target.document);
    REQUIRE(editor.setSelection(target.selection).ok());
    REQUIRE(editor.run(pasteSlice(editor.context(), copyAll(source)).value()).ok());
    CHECK(print(editor.document(), editor.selection()) == "{xabc^}");
    REQUIRE(editor.document().anchors->size() == 1);
    CHECK(editor.document().anchors->anchors()[0].start.offset == 2);
}

TEST_CASE("a field can take the place of a part of another field") {
    const Marked target = parse(u"{<1x[y>1z]}");
    Editor editor(target.document);
    REQUIRE(editor.setSelection(target.selection).ok());
    REQUIRE(
        editor.run(pasteSlice(editor.context(), from(target.document, copied(u"{[<1a>1]}"))).value()).ok());
    CHECK(validate(editor.document()).empty());
    CHECK(lastOf(editor.document()).text == u"x\uFFFCa\uFFFC");
    REQUIRE(editor.undo());
    CHECK(editor.document() == target.document);
}

TEST_CASE("an anchor whose content cannot be pasted is not pasted") {
    const Paragraph text = p({r(u"a"), obj(OpaqueInline{}), r(u"b")});
    const Document document = withBookmark(doc(text), 1, {{1}, 1}, {{1}, 2}, u"object");
    const Slice slice = copyAll(withBookmark(document, 2, {{1}, 2}, {{1}, 3}, u"b"));
    const Document result = pasted(doc(p()), slice, {{Dropped::OpaqueContent, 1}, {Dropped::Bookmark, 1}});
    CHECK(lastOf(result).text == u"ab");
    REQUIRE(result.anchors->size() == 1);
    CHECK(result.anchors->payload(0)->name == u"b");
    CHECK(result.anchors->anchors()[0].start.offset == 1);
    CHECK(pasted(document, slice, {{Dropped::Bookmark, 1}}).anchors->size() == 2);
}

TEST_CASE("a range of unknown markers and the details of a picture depend on their document") {
    Image image;
    image.altText = u"picture";
    image.original = ref(OpaqueXml{"<w:drawing/>", {}, {}, {}, {}});
    AnchorPayload payload;
    payload.xml = ref(OpaqueXml{"<w:permStart/>", {}, {}, {}, {}});
    const Document document =
        withAnchor(doc(p({obj(image)})), AnchorKind::OpaqueRange, 1, {{1}, 0}, {{1}, 1}, payload);
    const Document result =
        pasted(doc(p()), copyAll(document), {{Dropped::ImageDetails, 1}, {Dropped::OpaqueContent, 1}});
    const auto& copy = std::get<Ref<Image>>(lastOf(result).objects.at(0));
    CHECK(copy->altText == u"picture");
    CHECK_FALSE(copy->original);
    CHECK(result.anchors->size() == 0);
    CHECK(pasted(document, copyAll(document)).anchors->size() == 2);
}

TEST_CASE("a section keeps its headers only within its document") {
    Paragraph end = p(u"a");
    SectionProps section = only(&SectionProps::headerDefault, StoryId{2});
    section.columnCount = 2;
    end.mark.sectionBreak = ref(section);
    const Document document = doc(end, p(u"b"), story(StoryKind::Header, p(u"header")));
    const auto sectionOf = [](const Document& result) {
        return get<Paragraph>(body(result), body(result).size() - 2).mark.sectionBreak;
    };
    CHECK(sectionOf(pasted(document, copyAll(document)))->headerDefault == StoryId{2});
    const Document other = pasted(doc(p()), copyAll(document), {{Dropped::HeadersAndFooters, 1}});
    CHECK_FALSE(sectionOf(other)->headerDefault);
    CHECK(sectionOf(other)->columnCount == 2U);
}

// --- Unknown formatting

TEST_CASE("unknown formatting that cannot go to another document is counted") {
    const auto element = [](std::string xml) { return OpaqueXml{std::move(xml), {}, {}, {}, {}}; };
    OpaqueXml picture = element("<w:x r:id=\"rId1\"/>");
    picture.relationships.emplace_back();
    UnknownProps unknown;
    unknown.elements = {picture,
                        element("<w14:glow w14:rad=\"1\"><w14:color/></w14:glow>"),
                        element("<w:x w:val='a > b'/>"),
                        element("<w:x>Ann was here</w:x>"),
                        element("<w:x><![CDATA[Ann]]></w:x>"),
                        element("<w:cellMerge w:id=\"1\" w:author=\"Ann\"/>"),
                        element("<w:x w:initials = 'A'/>")};
    unknown.attributes = {{"", "w:themeColor", "accent1", {}}, {"", "w:author", "Ann", {}}};
    RunProps run;
    run.unknown = unknown;
    const Document source = doc(p({r(u"a", run)}));
    const Document result = pasted(doc(p()), copyAll(source), {{Dropped::UnknownFormatting, 6}});
    const UnknownProps& left = lastOf(result).runs[0].props->unknown;
    CHECK(left.elements == std::vector<OpaqueXml>{unknown.elements[1], unknown.elements[2]});
    CHECK(left.attributes == std::vector<UnknownAttribute>{unknown.attributes[0]});
    CHECK(lastOf(pasted(source, copyAll(source))).runs[0].props->unknown == unknown);
}

TEST_CASE("unknown data of a list is counted, but not what does not show") {
    const auto element = [](std::string xml) { return OpaqueXml{std::move(xml), {}, {}, {}, {}}; };
    NumberingLevel level;
    level.unknown.elements = {element("<w:lvlPicBulletId w:val=\"0\"/>")};
    level.unknown.attributes = {{"", "w:tplc", "04090001", {}}, {"", "w:tentative", "1", {}}};
    Numbering numbering;
    numbering.abstracts.push_back({{1}, {level}, {}, {}, {}});
    numbering.abstracts[0].unknown.elements = {element("<w:nsid w:val=\"1\"/>"),
                                               element("<w:tmpl w:val=\"1\"/>"),
                                               element("<w:name w:val=\"list\"/>")};
    numbering.instances.push_back({{1}, {1}, {{0, {}, level, {}}}, {}});
    numbering.instances[0].overrides[0].unknown.elements = {element("<w:x/>")};
    numbering.instances[0].unknown.attributes = {{"", "w16cid:durableId", "1", {}}, {"", "w:x", "1", {}}};
    Paragraph text = p(u"a");
    text.props = ref(only(&ParagraphProps::numbering, NumId{1}));
    Document source = doc(text, p(u"b"));
    source.numbering = ref(numbering);
    // One each of the two levels, the definition, the override and the list.
    const Document result = pasted(doc(p()), copyAll(source), {{Dropped::UnknownFormatting, 5}});
    CHECK(result.numbering->abstracts.at(0).levels.at(0).unknown == UnknownProps{});
    CHECK(pasted(source, copyAll(source)).numbering == source.numbering);
}

TEST_CASE("an empty paragraph with unknown direct formatting keeps its properties") {
    ParagraphProps props;
    props.unknown.attributes = {{"", "w:x", "1", {}}};
    Paragraph empty = p();
    empty.props = ref(props);
    CHECK(*lastOf(pasted(doc(empty), copied(u"H{[ab]}"))).props == props);
    props.unknown = {};
    props.style = "Missing"; // an unknown style is the default one
    empty.props = ref(props);
    CHECK(lastOf(pasted(doc(empty), copied(u"c{[ab]}"))).props->alignment == Alignment::Center);
}

TEST_CASE("an ordinary list of Word is pasted into another document without a report") {
    const auto element = [](std::string xml) { return OpaqueXml{std::move(xml), {}, {}, {}, {}}; };
    Numbering numbering;
    AbstractNumbering& definition = numbering.abstracts.emplace_back();
    definition.id = {1};
    definition.unknown.elements = {element("<w:nsid w:val=\"1A2B3C4D\"/>"),
                                   element("<w:multiLevelType w:val=\"hybridMultilevel\"/>"),
                                   element("<w:tmpl w:val=\"5E6F7A8B\"/>")};
    definition.unknown.attributes = {{"", "w15:restartNumberingAfterBreak", "0", {}}};
    for (std::uint32_t i = 0; i < 9; ++i) {
        NumberingLevel& level = definition.levels.emplace_back();
        level.level = i;
        level.unknown.attributes = {{"", "w:tplc", "04090001", {}}, {"", "w:tentative", "1", {}}};
    }
    numbering.instances.push_back({{1}, {1}, {}, {}});
    numbering.instances[0].unknown.attributes = {{"", "w16cid:durableId", "1", {}}};
    Paragraph text = p(u"a");
    text.props = ref(only(&ParagraphProps::numbering, NumId{1}));
    Document source = doc(text, p(u"b"));
    source.numbering = ref(numbering);
    pasted(doc(p()), copyAll(source));

    definition.levels[2].unknown.elements = {element("<w:lvlPicBulletId w:val=\"0\"/>")};
    source.numbering = ref(numbering);
    pasted(doc(p()), copyAll(source), {{Dropped::UnknownFormatting, 1}});
}

TEST_CASE("nothing of a field marker's XML gets into another document") {
    const Document source = parse(u"{<1a=1b>1}").document;
    Paragraph secret = get<Paragraph>(body(source), 0);
    for (InlineObject& object : secret.objects) {
        OpaqueInline marker = *std::get<Ref<OpaqueInline>>(object);
        marker.xml = ref(OpaqueXml{"<w:r><w:delInstrText>Ann</w:delInstrText></w:r>", {}, {}, {}, {}});
        object = ref(marker);
    }
    const Document result =
        pasted(doc(p()), copyAll(withBody(source, blocks(secret))), {{Dropped::Field, 1}});
    CHECK(lastOf(result).text == u"ab");
    CHECK(lastOf(result).objects.empty());
}

TEST_CASE("an anchor that is lost with its content is counted, but no bookmark with a hidden name") {
    const Document text = doc(p({r(u"a"), obj(OpaqueInline{}), r(u"b")}));
    const auto lost = [](const Document& document) {
        DropReport dropped;
        Editor editor(doc(p()));
        CHECK(pasteSlice(editor.context(), copyAll(document), &dropped).ok());
        dropped[Dropped::OpaqueContent] -= 1; // the object
        std::erase_if(dropped, [](const auto& each) { return each.second == 0; });
        return dropped;
    };
    CHECK(lost(withThread(text, {{1}, 1}, {{1}, 2})) == DropReport{{Dropped::Comment, 1}});
    CHECK(lost(withBookmark(text, 1, {{1}, 1}, {{1}, 2}, u"_Toc1")).empty());
    AnchorPayload payload;
    payload.xml = emptyOf<OpaqueXml>();
    CHECK(lost(withAnchor(text, AnchorKind::OpaqueRange, 1, {{1}, 1}, {{1}, 2}, payload)) ==
          DropReport{{Dropped::OpaqueContent, 1}});
    CHECK(lost(withAnchor(text, AnchorKind::InlineWrapper, 1, {{1}, 1}, {{1}, 2}, payload)) ==
          DropReport{{Dropped::ContentControl, 1}});
}

TEST_CASE("a bookmark is not pasted beside one whose name differs only in case") {
    const Document source = withBookmark(parse(u"{Pasted}").document, 1, {{1}, 0}, {{1}, 6}, u"intro");
    Field reference;
    reference.spec = {FieldKind::Ref, u"REF intro", u"intro", false};
    const Document target =
        withBookmark(doc(p(u"Original"), p({obj(reference)}), p()), 1, {{1}, 0}, {{1}, 8}, u"Intro");
    const Document result = pasted(target, copyAll(source), {{Dropped::Bookmark, 1}});
    REQUIRE(result.anchors->size() == 1);
    CHECK(result.anchors->payload(0)->name == u"Intro");
    const FieldValues values = computeFieldValues(result);
    REQUIRE(values.find({2}, 0));
    CHECK(values.find({2}, 0)->text == u"Original");
}

TEST_CASE("a hidden bookmark can take the place of itself, but not of a tracked deletion") {
    const Document document =
        withBookmark(parse(u"{Alpha} {Beta}").document, 1, {{1}, 0}, {{1}, 5}, u"_Toc000000007");
    const Slice copied = copyAll(document);
    for (const bool tracking : {false, true}) {
        Editor editor(document);
        editor.setTracking(tracking);
        REQUIRE(editor.setSelection({{{1}, 0}, {{2}, 4}}).ok());
        const Result<Transaction> paste = pasteSlice(editor.context(), copied);
        REQUIRE(paste.ok());
        REQUIRE(editor.run(paste.value()).ok());
        const AnchorTable& anchors = *editor.document().anchors;
        REQUIRE(anchors.size() == (tracking ? 2 : 1));
        CHECK(anchors.payload(0)->name == u"_Toc000000007");
        if (tracking)
            CHECK(anchors.payload(1)->name != u"_Toc000000007");
    }
}

TEST_CASE("a hidden bookmark whose name is taken gets a new one, with what refers to it") {
    // The names differ in their case.
    const Document target = withBookmark(parse(u"{old}").document, 1, {{1}, 0}, {{1}, 3}, u"_Ref000000001");
    Piece linked = r(u"link");
    linked.run.link = ref(Link{{}, u"_ref000000001", {}, {}});
    Piece outside = r(u"outside");
    outside.run.link = ref(Link{u"https://example.org", u"_ref000000001", {}, {}});
    const auto referring = [](std::u16string instruction, std::u16string bookmark) {
        Field result;
        result.spec = {FieldKind::Ref, std::move(instruction), std::move(bookmark), false};
        return result;
    };
    Field outer = referring(u"IF \\_ref000000001 x", {});
    outer.spec.kind = FieldKind::Unknown;
    outer.cached = test::slice({obj(referring(u"REF  \"_REF000000001\"\\h ", u"_REF000000001"))});
    FieldBlock list = contents(p(u"entry"));
    list.field = ref(FieldSpec{FieldKind::Toc, u"TOC \\b _ref000000001", {}, false});
    Document source = doc(p({r(u"new"), obj(referring(u"REF _ref000000001 \\h", u"_ref000000001")), linked,
                             outside, obj(outer), obj(referring(u"REF _other", u"_other"))}),
                          list, p(u"end"));
    source = withBookmark(source, 5, {{1}, 0}, {{1}, 3}, u"_ref000000001");
    source = withBookmark(source, 6, {{4}, 0}, {{4}, 3}, u"_free");

    const Document result = pasted(target, copyAll(source)); // nothing is reported
    REQUIRE(result.anchors->size() == 3);
    CHECK(result.anchors->payload(0)->name == u"_Ref000000001");
    const std::u16string name = result.anchors->payload(1)->name;
    CHECK(name.starts_with(u"_ref"));
    CHECK(name.size() == 13);
    CHECK(name != u"_ref000000001");
    CHECK(result.anchors->payload(2)->name == u"_free");
    const Paragraph& text = get<Paragraph>(body(result), 0);
    const auto specOf = [](const InlineObject& object) { return std::get<Ref<Field>>(object)->spec; };
    CHECK(specOf(text.objects.at(0)).target == name);
    CHECK(specOf(text.objects.at(0)).instruction == u"REF " + name + u" \\h");
    const Field& now = *std::get<Ref<Field>>(text.objects.at(1));
    CHECK(now.spec.instruction == u"IF \\_ref000000001 x"); // the switch _ and a word
    CHECK(specOf(now.cached.objects.at(0)).target == name);
    CHECK(specOf(now.cached.objects.at(0)).instruction == u"REF  \"" + name + u"\"\\h ");
    const std::u16string missing = specOf(text.objects.at(2)).target; // it did not come along
    CHECK(missing != u"_other");
    CHECK(specOf(text.objects.at(2)).instruction == u"REF " + missing);
    std::vector<std::u16string> links;
    for (const Run& run : text.runs)
        if (run.link)
            links.push_back(run.link->anchor);
    CHECK(links == std::vector<std::u16string>{name, u"_ref000000001"}); // the second is a place elsewhere
    CHECK(get<FieldBlock>(body(result), 1).field->instruction == u"TOC \\b " + name);

    // Within one document too, where the first one keeps its name.
    const Document twice = pasted(source, copyAll(source));
    CHECK(twice.anchors->size() == 4);
    CHECK(get<Paragraph>(body(twice), 0) == get<Paragraph>(body(source), 0));
}

TEST_CASE("a reference from another document whose hidden bookmark stays behind shows that it is missing") {
    const auto field = [](FieldKind kind, std::u16string instruction, std::u16string bookmark) {
        Field result;
        result.spec = {kind, std::move(instruction), std::move(bookmark), false};
        return obj(result);
    };
    const auto linkTo = [](std::u16string url, std::u16string bookmark) {
        Piece result = r(u"link");
        result.run.link = ref(Link{std::move(url), std::move(bookmark), {}, {}});
        return result;
    };
    const std::u16string old = u"_Toc000000001";
    FieldBlock list = contents(p({linkTo({}, old), field(FieldKind::PageRef, u"PAGEREF " + old, old)}));
    list.field = ref(FieldSpec{FieldKind::Toc, u"TOC \\b _part \\t \"_Style,1\"", {}, false});
    const Document source =
        doc(list, p({field(FieldKind::Ref, u"REF _toc000000001 \\h", u"_toc000000001"), linkTo({}, u"_Ref5"),
                     linkTo(u"https://example.org", old), field(FieldKind::Ref, u"REF visible", u"visible"),
                     field(FieldKind::Seq, u"SEQ _number", u"_number"),
                     field(FieldKind::Unknown, u"NOTEREF " + old + u" \\h", {}),
                     field(FieldKind::Unknown, u"HYPERLINK \"x\" \\t \"_blank\"", {})}));
    const auto check = [&](const Document& target, std::size_t at) {
        const Document result = pasted(target, copyAll(source));
        const Paragraph& entry = get<Paragraph>(get<FieldBlock>(body(result), at).children, 0);
        const Paragraph& text = get<Paragraph>(body(result), at + 1);
        const auto specOf = [](const Paragraph& paragraph, std::size_t index) {
            return std::get<Ref<Field>>(paragraph.objects.at(index))->spec;
        };
        const std::u16string name = specOf(entry, 0).target;
        CHECK(name.starts_with(u"_Toc"));
        CHECK(name.size() == 13);
        CHECK(name != old);
        CHECK(specOf(entry, 0).instruction == u"PAGEREF " + name);
        CHECK(entry.runs.at(0).link->anchor == name); // all of them the same
        CHECK(specOf(text, 0).target == name);
        CHECK(specOf(text, 0).instruction == u"REF " + name + u" \\h");
        CHECK(specOf(text, 3).instruction == u"NOTEREF " + name + u" \\h");
        std::vector<std::u16string> links;
        for (const Run& run : text.runs)
            if (run.link)
                links.push_back(run.link->anchor);
        REQUIRE(links.size() == 2);
        CHECK(links.at(0) != u"_Ref5");
        CHECK(links.at(0) != name);
        CHECK(links.at(1) == old); // a place elsewhere
        const std::u16string part = get<FieldBlock>(body(result), at).field->instruction;
        CHECK(part.starts_with(u"TOC \\b _"));
        CHECK(part.find(u"_part") == std::u16string::npos);
        CHECK(part.ends_with(u" \\t \"_Style,1\""));
        // No names of hidden bookmarks.
        CHECK(specOf(text, 1).target == u"visible");
        CHECK(specOf(text, 2) == FieldSpec{FieldKind::Seq, u"SEQ _number", u"_number", false});
        CHECK(specOf(text, 4).instruction == u"HYPERLINK \"x\" \\t \"_blank\"");
    };
    check(doc(p()), 0);
    check(withBookmark(parse(u"{Other} {}").document, 1, {{1}, 0}, {{1}, 5}, old), 1);

    // Within one document they still lead to the same place.
    const Document same = withBookmark(source, 1, {{3}, 0}, {{3}, 1}, old);
    const Slice entries = copySlice(same, {{{2}, 0}, {{2}, 5}});
    const Document twice = pasted(same, entries);
    CHECK(twice.anchors->size() == 1);
    const Paragraph& last = get<Paragraph>(body(twice), body(twice).size() - 1);
    CHECK(std::get<Ref<Field>>(last.objects.back())->spec.target == old);
}

TEST_CASE("a paste over part of a field never gives two bookmarks one name") {
    const Document plain = parse(u"{a<1b=1c>1d}").document;
    constexpr std::uint32_t size = 7;
    const auto eachRange = [](const auto& use) {
        for (std::uint32_t from = 0; from < size; ++from)
            for (std::uint32_t to = from + 1; to <= size; ++to)
                use(Position{{1}, from}, Position{{1}, to});
    };
    for (const std::u16string name : {u"_Toc000000001", u"seen"})
        eachRange([&](Position start, Position end) {
            const Document document = withBookmark(plain, 1, start, end, name);
            const Slice copied = copyAll(document);
            eachRange([&](Position from, Position to) {
                INFO(start.offset << " to " << end.offset << ", over " << from.offset << " to " << to.offset);
                Editor editor(document);
                REQUIRE(editor.setSelection({from, to}).ok());
                const Result<Transaction> paste = pasteSlice(editor.context(), copied);
                REQUIRE(paste.ok());
                REQUIRE(editor.run(paste.value()).ok());
                const AnchorTable& anchors = *editor.document().anchors;
                std::size_t count = 0;
                for (std::size_t i = 0; i < anchors.size(); ++i)
                    count += anchors.payload(i)->name == name ? 1U : 0U;
                CHECK(count == 1);
                REQUIRE(editor.undo());
                CHECK(editor.document() == document);
            });
        });
}

TEST_CASE("the order of pasted fields does not decide which names change") {
    const auto field = [](FieldKind kind, std::u16string instruction, std::u16string bookmark) {
        Field result;
        result.spec = {kind, std::move(instruction), std::move(bookmark), false};
        return obj(result);
    };
    const Piece note = field(FieldKind::Unknown, u"NOTEREF _custom \\h", {});
    const Piece other = field(FieldKind::Unknown, u"OTHER _custom", {});
    const Piece known = field(FieldKind::Ref, u"REF _custom", u"_custom");
    const Document result = pasted(doc(p()), copyAll(doc(p({note, other, known, note, other}))));
    std::vector<FieldSpec> specs;
    for (const InlineObject& object : get<Paragraph>(body(result), 0).objects)
        specs.push_back(std::get<Ref<Field>>(object)->spec);
    REQUIRE(specs.size() == 5);
    CHECK(specs[2].target != u"_custom");
    for (const std::size_t i : {0U, 3U})
        CHECK(specs[i].instruction == u"NOTEREF " + specs[2].target + u" \\h");
    for (const std::size_t i : {1U, 4U})
        CHECK(specs[i].instruction == u"OTHER _custom"); // it may be no name there
}

TEST_CASE("a pasted link to the top of the document stays one") {
    Piece top = r(u"up");
    top.run.link = ref(Link{{}, u"_top", {}, {}});
    const Document result = pasted(doc(p()), copyAll(doc(p({top}))));
    CHECK(get<Paragraph>(body(result), 0).runs.at(0).link->anchor == u"_top");
}

TEST_CASE("a hidden bookmark from another document does not capture what refers to its name") {
    const std::u16string name = u"_Toc000000001";
    const Document source = withBookmark(parse(u"{Heading} {}").document, 1, {{1}, 0}, {{1}, 7}, name);
    Field entry;
    entry.spec = {FieldKind::PageRef, u"PAGEREF _TOC000000001", u"_TOC000000001", false};
    Piece linked = r(u"link");
    linked.run.link = ref(Link{{}, name, {}, {}});
    for (const Piece& reference : {obj(entry), linked}) {
        const Document target = doc(p({reference}), p());
        const Document result = pasted(target, copyAll(source));
        REQUIRE(result.anchors->size() == 1);
        CHECK(result.anchors->payload(0)->name.starts_with(u"_Toc"));
        CHECK(result.anchors->payload(0)->name != name);
        CHECK(get<Paragraph>(body(result), 0) == get<Paragraph>(body(target), 0));

        // In one document, cut and paste keeps the reference.
        const Document whole =
            withBookmark(doc(p({reference}), p(u"Heading"), p()), 1, {{2}, 0}, {{2}, 7}, name);
        Editor editor(whole);
        REQUIRE(editor.setSelection({{{2}, 0}, {{3}, 0}}).ok());
        const Slice cut = copySlice(whole, editor.selection());
        REQUIRE(editor.run(deleteSelection(editor.context(), DeleteUnit::GraphemeAfter)).ok());
        REQUIRE(editor.document().anchors->size() == 0);
        const Document moved = pasted(editor.document(), cut);
        REQUIRE(moved.anchors->size() == 1);
        CHECK(moved.anchors->payload(0)->name == name);
    }
}

// --- Styles

TEST_CASE("a style of the same kind and name is the target's") {
    const Document source = withStyles(doc(styled(u"a", "berschrift1"), p(u"b")),
                                       {style("berschrift1", StyleKind::Paragraph, u"heading 1")});
    const Document target = withStyles(doc(p()), {style("Heading1", StyleKind::Paragraph, u"heading 1"),
                                                  style("x", StyleKind::Character, u"heading 1")});
    const Document result = pasted(target, copyAll(source));
    CHECK(get<Paragraph>(body(result), 0).props->style == "Heading1");
    CHECK(result.styles == target.styles);

    const Document otherKind = withStyles(doc(p()), {style("H", StyleKind::Character, u"heading 1")});
    CHECK(pasted(otherKind, copyAll(source)).styles->styles.size() == 2);
}

TEST_CASE("a style that is new is added with its chain, and gets a free ID") {
    Style top = style("A", StyleKind::Paragraph, u"top", "B");
    top.isDefault = true;
    top.next = "C";
    top.link = "D";
    Style base = style("B", StyleKind::Paragraph, u"base", "Normal");
    base.paragraph = ref(only(&ParagraphProps::spaceAfter, 5));
    Style linked = style("D", StyleKind::Character, u"linked");
    linked.link = "A";
    const Document source = withStyles(doc(styled(u"a", "A"), p(u"b")),
                                       {top, base, style("C", StyleKind::Paragraph, u"next", "A"), linked,
                                        style("Normal", StyleKind::Paragraph, u"Normal"),
                                        style("Z", StyleKind::Paragraph, u"unused")});
    const Document target = withStyles(
        doc(p()), {style("N", StyleKind::Paragraph, u"Normal"), style("A", StyleKind::Table, u"other"),
                   style("A2", StyleKind::Table, u"more"), style("D", StyleKind::Paragraph, u"another")});
    const Document result = pasted(target, copyAll(source));
    CHECK(result.styles->styles.size() == 8);
    const Style& added = styleNamed(result, u"top");
    CHECK(added.id == "A3");
    CHECK_FALSE(added.isDefault);
    CHECK(added.basedOn == "B");
    CHECK(added.next == "C");
    CHECK(added.link == "D2");
    CHECK(styleNamed(result, u"base").basedOn == "N");
    CHECK(styleNamed(result, u"base").paragraph->spaceAfter == Emu{5});
    CHECK(styleNamed(result, u"next").basedOn == "A3");
    CHECK(styleNamed(result, u"linked").link == "A3");
    CHECK(get<Paragraph>(body(result), 0).props->style == "A3");
    CHECK(pasted(result, copyAll(source)).styles == result.styles); // the second time all are there
}

TEST_CASE("references to styles are translated wherever they are") {
    const auto named = [](StyleId id) { return ref(only(&RunProps::style, std::move(id))); };
    Field inner;
    inner.props = named("X");
    Field outer;
    Piece saved = obj(inner);
    saved.run.props = named("X");
    outer.cached = test::slice({saved});
    Paragraph text = p({obj(outer)});
    text.mark.props = named("X");
    ParagraphProps props = only(&ParagraphProps::numbering, NumId{1});
    text.props = ref(props);
    Table framed = table(row(cell(p(u"t"))));
    framed.props = ref(only(&TableProps::style, "T"));
    Document source = doc(text, framed, p(u"b"));

    Style forTable = style("T", StyleKind::Table, u"table");
    TablePartStyle part;
    part.run = named("X");
    part.paragraph = ref(only(&ParagraphProps::style, "P"));
    forTable.parts = {part};
    source =
        withStyles(source, {style("X", StyleKind::Character, u"x"), forTable,
                            style("P", StyleKind::Paragraph, u"p"), style("L", StyleKind::Paragraph, u"l")});
    NumberingLevel level;
    level.paragraphStyle = "L";
    level.run = named("X");
    Numbering numbering;
    numbering.abstracts.push_back({{1}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {1}, {{0, {}, level, {}}}, {}});
    source.numbering = ref(numbering);
    REQUIRE(validate(source).empty());

    std::vector<Style> taken;
    for (const char* id : {"X", "T", "P", "L"})
        taken.push_back(style(id, StyleKind::Numbering, u"taken"));
    const Document result = pasted(withStyles(doc(p()), taken), copyAll(source));
    const Paragraph& copy = get<Paragraph>(body(result), 0);
    CHECK(copy.mark.props->style == "X2");
    const auto& field = std::get<Ref<Field>>(copy.objects[0]);
    CHECK(field->cached.runs[0].props->style == "X2");
    CHECK(std::get<Ref<Field>>(field->cached.objects[0])->props->style == "X2");
    CHECK(get<Table>(body(result), 1).props->style == "T2");
    CHECK(styleNamed(result, u"table").parts[0].run->style == "X2");
    CHECK(styleNamed(result, u"table").parts[0].paragraph->style == "P2");
    const NumberingInstance& list = result.numbering->instances.at(0);
    CHECK(copy.props->numbering == list.id);
    const std::optional<NumberingLevel>& changed = list.overrides[0].definition;
    REQUIRE(changed.has_value());
    CHECK((changed && changed->paragraphStyle == "L2"));
    CHECK(result.numbering->findAbstract(list.abstractId)->levels[0].paragraphStyle == "L2");
    CHECK(result.numbering->findAbstract(list.abstractId)->levels[0].run->style == "X2");
}

TEST_CASE("text that looks the same in one style after a paste is one run") {
    RunProps lost = only(&RunProps::style, "Unknown");
    const Document source = doc(p({r(u"a"), r(u"b", lost)}));
    CHECK(lastOf(pasted(doc(p()), copyAll(source), {{Dropped::UnknownFormatting, 1}})).runs.size() == 1);
    CHECK(lastOf(pasted(source, copyAll(source))).text == u"abab"); // here an unknown style is kept
    CHECK(lastOf(pasted(source, copyAll(source))).runs.size() == 4);
}

// --- Lists

TEST_CASE("a list from another document is a new one for each paste, with one count") {
    const Slice slice = copied(u"{[} n1{a} n1l1{b} n2{c} {]}");
    const Document target = parse(u"n1{x}").document;
    const Document once = pasted(target, slice);
    CHECK(print(once, {}) == "n1{x} n3{a} n3l1{b} n4{c} n1{}");
    const Document twice = pasted(once, slice);
    CHECK(twice.numbering->instances.size() == 6);
    CHECK(twice.numbering->abstracts.size() == 6);
}

TEST_CASE("a list that was undone after copying returns with the same number") {
    const Document source = parse(u"{[} n2{a} {]}").document;
    const Slice slice = copyAll(source);
    Document before = parse(u"{}").document;
    before.id = source.id;
    before.numbering = emptyOf<Numbering>();
    const Document once = pasted(withStyles(before, {}), slice);
    CHECK(print(once, {}) == "{} n2{a} {}");
    CHECK(pasted(once, slice).numbering->instances.size() == 1);
}

// --- The same document

TEST_CASE("a slice knows its document after edits, undo and in another editor of it") {
    Editor editor(parse(u"{a} O {b}").document);
    const Slice slice = copyAll(editor.document());
    REQUIRE(editor.setSelection({{{3}, 1}, {{3}, 1}}).ok());
    REQUIRE(editor.run(pasteSlice(editor.context(), slice).value()).ok());
    REQUIRE(editor.undo());
    CHECK(editor.document().id == slice.content.id);
    pasted(editor.document(), slice);
    CHECK(parse(u"{a}").document.id != parse(u"{a}").document.id);
    CHECK(parse(u"{a}").document == parse(u"{a}").document);
}

// --- Limits

TEST_CASE("a paste that exceeds a limit is refused as a whole, and the error names the limit") {
    const auto nested = [](std::size_t depth) {
        Paragraph text = p(u"a");
        Block block = ref(text);
        for (std::size_t i = 0; i < depth; ++i)
            block =
                i % 2 == 0 ? Block(ref(table(row(cell(block, p()))))) : Block(ref(contents(p(), block, p())));
        return doc(block, p(u"end"));
    };
    constexpr DocumentLimits limits;
    const Slice deepest = copyAll(nested(limits.blockNesting));
    CHECK_FALSE(refusal(deepest));
    const auto isLimit = [](const std::optional<Error>& error, std::string_view name) {
        return error && error->code == ErrorCode::LimitExceeded &&
               error->message.find(name) != std::string::npos;
    };
    CHECK(isLimit(refusal(copyAll(nested(limits.blockNesting + 1))), "nesting of tables"));
    // The place counts as well.
    Editor editor(doc(table(row(cell(p()))), p()));
    const Result<Transaction> inside = pasteSlice(editor.context(), deepest);
    REQUIRE_FALSE(inside.ok());
    CHECK(isLimit(inside.error(), "nesting of tables"));

    Table wide = table(row(cell(p(u"a"))));
    wide.grid.assign(limits.tableColumns, 1);
    CHECK_FALSE(refusal(copyAll(doc(wide, p(u"b")))));
    wide.grid.push_back(1);
    CHECK(isLimit(refusal(copyAll(doc(wide, p(u"b")))), "table columns"));
    Cell span = cell(p(u"a"));
    span.props = ref(only(&CellProps::gridSpan, 4000000000U));
    wide = table(row(span));
    CHECK(isLimit(refusal(copyAll(doc(wide, p(u"b")))), "table columns"));

    Image image;
    image.pixelWidth = 10'000;
    image.pixelHeight = 10'000;
    CHECK_FALSE(refusal(copyAll(doc(p({obj(image)})))));
    ++image.pixelWidth;
    CHECK(isLimit(refusal(copyAll(doc(p({obj(image)})))), "pixels"));
    image.pixelWidth = image.pixelHeight = 65'536; // more than 32 bits
    CHECK(isLimit(refusal(copyAll(doc(p({obj(image)})))), "pixels"));

    Field field;
    for (std::size_t i = 1; i < limits.fieldNesting; ++i) {
        Field outer;
        outer.cached = test::slice({obj(field)});
        field = outer;
    }
    CHECK_FALSE(refusal(copyAll(doc(p({obj(field)})))));
    Field outer;
    outer.cached = test::slice({obj(field)});
    CHECK(isLimit(refusal(copyAll(doc(p({obj(outer)})))), "nesting of fields"));
}

// --- Slices from broken files

TEST_CASE("cycles and gaps in style chains are cut") {
    Style a = style("A", StyleKind::Paragraph, u"a", "B");
    Style b = style("B", StyleKind::Paragraph, u"b", "A");
    a.next = "Missing";
    b.link = "A"; // of the wrong kind
    std::vector<Style> styles{a, b, style("Self", StyleKind::Paragraph, u"self", "Self")};
    for (int i = 0; i < 200; ++i)
        styles.push_back(style("L" + std::to_string(i), StyleKind::Paragraph,
                               u"l" + std::u16string(1, static_cast<char16_t>(0x4E00 + i)),
                               "L" + std::to_string(i + 1)));
    const Document source = withStyles(
        doc(styled(u"a", "A"), styled(u"b", "Self"), styled(u"c", "L0"), styled(u"d", "Missing"), p(u"e")),
        styles);
    // Three references to nothing (of A, B and L199, and "Missing" in the text is that of A), and the chains
    // of A, Self and the 135 styles of more than 64 others.
    const Document result = pasted(doc(p()), copyAll(source), {{Dropped::UnknownFormatting, 140}});
    CHECK_FALSE(styleNamed(result, u"a").next);
    CHECK_FALSE(styleNamed(result, u"b").link);
    CHECK_FALSE(get<Paragraph>(body(result), 3).props->style);
    for (const Ref<Style>& each : result.styles->styles) {
        std::size_t length = 0;
        for (Ref<Style> at = each; at->basedOn; at = result.styles->find(*at->basedOn))
            REQUIRE(++length <= 64);
    }
}

TEST_CASE("missing lists, notes and comments are left out") {
    Paragraph text = p({r(u"a"), obj(NoteRef{{77}, false}), r(u"b"), obj(NoteRef{{1}, false})});
    text.props = ref(only(&ParagraphProps::numbering, NumId{9}));
    Document broken = doc(text, p(u"c"));
    Numbering numbering;
    numbering.instances.push_back({{9}, {8}, {}, {}}); // its definition is missing
    broken.numbering = ref(numbering);
    Comment comment;
    comment.id = {5};
    comment.story = {77};
    broken.comments = ref(CommentTable({comment}));
    std::vector<AnchorRecord> anchors;
    for (const std::uint64_t id : {5U, 6U}) {
        AnchorPayload payload;
        payload.comment = {id};
        anchors.push_back({{{id}, AnchorKind::CommentRange, {{1}, 0}, {{1}, 1}}, ref(payload)});
    }
    anchors.push_back({{{7}, AnchorKind::Bookmark, {{1}, 0}, {{66}, 1}}, ref(AnchorPayload{u"a", {}, {}})});
    anchors.push_back({{{8}, AnchorKind::Bookmark, {{1}, 0}, {{2}, 99}}, ref(AnchorPayload{u"b", {}, {}})});
    anchors.push_back({{{9}, AnchorKind::OpaqueRange, {{1}, 0}, {{1}, 1}}, nullptr});
    broken.anchors = ref(AnchorTable(anchors));
    Slice slice;
    slice.content = broken;
    slice.openEnd = true;
    for (const bool isSame : {false, true}) {
        const Document target = doc(p());
        const Document result = pasted(target, isSame ? from(target, slice) : slice,
                                       {{Dropped::Note, 2},
                                        {Dropped::Comment, 2},
                                        {Dropped::Bookmark, 2},
                                        {Dropped::OpaqueContent, 1},
                                        {Dropped::UnknownFormatting, 1}});
        CHECK(get<Paragraph>(body(result), 0).text == u"ab");
        CHECK_FALSE(get<Paragraph>(body(result), 0).props->numbering);
        CHECK(result.anchors->size() == 0);
    }
}

TEST_CASE("notes in notes and comments on comments end") {
    // Note 2 refers to itself and to note 3, which refers to note 2. The comment is on its own text.
    Paragraph first = p({obj(NoteRef{{2}, false}), obj(NoteRef{{3}, false}), r(u"x")});
    Paragraph second = p({obj(NoteRef{{2}, false}), r(u"y")});
    Document document = doc(p({r(u"a"), obj(NoteRef{{2}, false})}), story(StoryKind::Footnote, first),
                            story(StoryKind::Footnote, second), story(StoryKind::Comment, p(u"z")));
    Comment comment;
    comment.id = {1};
    comment.story = {4};
    Comment reply = comment; // to itself, with the same text
    reply.id = {2};
    reply.parent = CommentId{2};
    document.comments = ref(CommentTable({comment, reply}));
    AnchorPayload payload;
    payload.comment = {1};
    document = withAnchor(document, AnchorKind::CommentRange, 1, {{1}, 0}, {{1}, 1}, payload);
    const BlockId z = get<Paragraph>(document.stories->find({4})->blocks, 0).id;
    document = withAnchor(document, AnchorKind::CommentRange, 2, {z, 0}, {z, 1}, payload);
    payload.comment = {2};
    document = withAnchor(document, AnchorKind::CommentRange, 3, {z, 0}, {z, 1}, payload);
    REQUIRE(validate(document).empty());

    const Slice slice = copyAll(document);
    CHECK(slice.content.stories->all().size() == 4);
    const Document result = pasted(doc(p()), slice, {{Dropped::Note, 2}, {Dropped::Comment, 2}});
    CHECK(count(result, StoryKind::Footnote) == 1);
    CHECK(count(result, StoryKind::Comment) == 1);
    CHECK(result.comments->all().size() == 1);
}

TEST_CASE("a slice with missing or wrong nodes is refused") {
    const auto isRefused = [](const Block& block) {
        Slice slice;
        slice.content = doc(p());
        slice.content = withBody(slice.content, BlockList(std::vector<Block>{block}));
        return refusal(slice).has_value();
    };
    CHECK_FALSE(isRefused(ref(p(u"a"))));
    CHECK(isRefused(Ref<Paragraph>()));
    Paragraph bad = p(u"a");
    bad.runs.clear();
    CHECK(isRefused(ref(bad)));
    bad = p(u"a");
    bad.props = nullptr;
    CHECK(isRefused(ref(bad)));
    bad = p({obj(Break{})});
    bad.objects[0] = Ref<Image>();
    CHECK(isRefused(ref(bad)));
    bad = p(u"a\x01");
    CHECK(isRefused(ref(bad)));
    bad = p(u"a");
    bad.runs[0].props = nullptr;
    CHECK(isRefused(ref(bad)));
    CHECK(isRefused(ref(Wrapper{{}, emptyOf<OpaqueXml>(), {}})));
    CHECK(isRefused(ref(contents(table(row(cell(p())))))));
    CHECK(isRefused(ref(table(row(cell())))));
    Table missing;
    missing.rows = {nullptr};
    CHECK(isRefused(ref(missing)));
    Row line;
    line.cells = {nullptr};
    missing.rows = {ref(line)};
    CHECK(isRefused(ref(missing)));
    CHECK_FALSE(isRefused(ref(Table()))); // no rows is a valid table
    OpaqueInline marker;
    marker.xml = nullptr;
    CHECK(isRefused(ref(p({obj(marker)}))));
    Slice nothing;
    nothing.content.stories = nullptr;
    CHECK(refusal(nothing));
}

} // namespace de::test::slices
