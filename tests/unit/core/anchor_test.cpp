#include "core/edit/step.h"

#include "core/model/validate.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;

// The tables below are SPEC 6.1, one line per case. A document is written as text: "|" stands between two
// paragraphs, which get the block IDs 1, 2, ..., "~" is a character of two units, and [], () and {} mark the
// ranges of the anchors 1, 2 and 3. A result without a pair of brackets says that the anchor is gone.
namespace {

struct Marked {
    std::vector<std::u16string> texts{u""};
    // By anchor ID. Positions name the paragraph by its index, so that new blocks can be compared too.
    std::map<std::uint64_t, std::pair<Position, Position>> ranges = {};

    // For the failure message as well as for comparing.
    std::string describe() const {
        std::string result;
        for (const std::u16string& text : texts) {
            for (const char16_t unit : text)
                result += unit < 0x80 ? static_cast<char>(unit) : unit < 0xDC00 ? '~' : '_';
            result += '|';
        }
        for (const auto& [id, range] : ranges)
            for (const auto& [name, place] :
                 {std::pair(" from ", range.first), std::pair(" to ", range.second)})
                result += name + std::to_string(place.block.value) + ":" + std::to_string(place.offset);
        return result;
    }
};

Marked parse(std::string_view marked) {
    Marked result;
    for (const char c : marked) {
        const Position here{{result.texts.size() - 1},
                            static_cast<std::uint32_t>(result.texts.back().size())};
        const std::size_t opening = std::string_view("[({").find(c);
        const std::size_t closing = std::string_view("])}").find(c);
        if (opening != std::string_view::npos)
            result.ranges[opening + 1] = {here, here};
        else if (closing != std::string_view::npos)
            result.ranges.at(closing + 1).second = here;
        else if (c == '|')
            result.texts.emplace_back();
        else if (c == '~')
            result.texts.back() += u"\U0001F469";
        else
            result.texts.back() += static_cast<char16_t>(c);
    }
    return result;
}

// The same from a document. Paragraphs of the body only.
Marked read(const Document& document) {
    Marked result;
    result.texts.clear();
    std::map<BlockId, std::uint64_t> index;
    eachNode(body(document), [&](const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
            index[node->id] = result.texts.size();
            result.texts.push_back(node->text);
        }
    });
    for (const Anchor& anchor : document.anchors->anchors())
        result.ranges[anchor.id.value] = {{{index.at(anchor.start.block)}, anchor.start.offset},
                                          {{index.at(anchor.end.block)}, anchor.end.offset}};
    return result;
}

Ref<AnchorPayload> payload(AnchorKind kind) {
    switch (kind) {
    case AnchorKind::Bookmark:
        return ref(AnchorPayload{u"name", {}, {}});
    case AnchorKind::CommentRange:
        return ref(AnchorPayload{{}, {}, {1}});
    default:
        return ref(AnchorPayload{{}, ref(OpaqueXml{"<w:sdt/>", {}, {}, {}, {}}), {}});
    }
}

AnchorRecord record(std::uint64_t id, AnchorKind kind, Position start, Position end) {
    return {{{id}, kind, start, end}, payload(kind)};
}

// The kinds are those of the anchors 1, 2 and 3. The document has a comment 1.
Document document(std::string_view marked, const std::array<AnchorKind, 3>& kinds) {
    const Marked content = parse(marked);
    std::vector<Block> paragraphs;
    for (std::size_t i = 0; i < content.texts.size(); ++i) {
        Paragraph paragraph = p(content.texts[i]);
        paragraph.id = {i + 1};
        paragraphs.push_back(ref(std::move(paragraph)));
    }
    Paragraph note = p(u"a comment");
    note.id = {50};
    Document result = withBody(doc(p(), story(StoryKind::Comment, note)), BlockList(paragraphs));
    Comment comment;
    comment.id = {1};
    comment.story = {2};
    result.comments = ref(CommentTable({comment}));
    std::vector<AnchorRecord> records;
    for (const auto& [id, range] : content.ranges) {
        const auto& [start, end] = range;
        records.push_back(record(id, kinds.at(id - 1), {{start.block.value + 1}, start.offset},
                                 {{end.block.value + 1}, end.offset}));
    }
    result.anchors = ref(AnchorTable(records));
    return result;
}

// --- Steps

Step type(std::uint32_t from, std::uint32_t to, const std::u16string& text, std::uint64_t block = 1) {
    return ReplaceText{{block}, from, to, slice({r(text)})};
}
Step split(std::uint32_t offset) { return SplitParagraph{{1}, offset, {}, {}, {100}}; }
Step join() { return JoinParagraphs{{1}, {2}, {}, {}}; }

Block node(std::uint64_t id, std::string_view text) {
    Paragraph paragraph = p(parse(text).texts.front());
    paragraph.id = {id};
    return ref(std::move(paragraph));
}
// Puts other blocks in the place of `count` blocks of the body.
Step put(std::size_t index, std::size_t count, std::vector<Block> blocks = {},
         std::optional<Position> fallback = {}) {
    return ReplaceChildren{StoryId{1}, index, count, std::move(blocks), fallback};
}

// --- Checks

// Applies the step, undoes and redoes it. "refused" stands for a step that fails.
void check(std::string_view before, const std::array<AnchorKind, 3>& kinds, const Step& step,
           std::string_view expected) {
    const Document original = document(before, kinds);
    INFO(before << " with " << static_cast<int>(kinds.front()) << " should become " << expected);
    REQUIRE(validate(original).empty());
    Document changed = original;
    const Result<Applied> applied = applyStep(changed, step);
    if (expected == "refused") {
        CHECK_FALSE(applied.ok());
        CHECK(changed.stories == original.stories);
        CHECK(changed.anchors == original.anchors);
        return;
    }
    REQUIRE(applied.ok());
    CHECK(read(changed).describe() == parse(expected).describe());
    CHECK(validate(changed).empty());
    CHECK(validateTouched(original, changed).empty());

    // Every anchor that changed is recorded, and no other.
    std::vector<AnchorPatch> expectedPatches;
    for (std::size_t i = 0; i < original.anchors->size(); ++i) {
        const AnchorRecord old = original.anchors->at(i);
        const std::optional<AnchorRecord> now = changed.anchors->find(old.anchor.id);
        if (now != old)
            expectedPatches.push_back({old.anchor.id, old, now});
        if (now)
            CHECK(now->payload == old.payload); // the very same
    }
    const std::vector<AnchorPatch>& patches = applied.value().anchors;
    REQUIRE(patches.size() == expectedPatches.size());
    for (std::size_t i = 0; i < patches.size(); ++i) {
        CHECK(patches[i].id == expectedPatches[i].id);
        CHECK(patches[i].before == expectedPatches[i].before);
        CHECK(patches[i].after == expectedPatches[i].after);
    }

    Document again = changed;
    REQUIRE(undoStep(again, applied.value()).ok());
    CHECK(again == original);
    REQUIRE(redoStep(again, applied.value()).ok());
    CHECK(again == changed);
}

void check(std::string_view before, AnchorKind kind, const Step& step, std::string_view expected) {
    check(before, {kind, kind, kind}, step, expected);
}

} // namespace

TEST_CASE("each kind of anchor follows every edit as in the table of SPEC 6.1") {
    struct Case {
        std::string before = {};
        Step step = SetPart{};
        std::string bookmark = {}; // and a comment range
        std::string wrapper = {};  // empty: one cannot be there
        std::string opaque = {};
    };
    const std::vector<Case> cases{
        // Insert at each edge, inside and outside.
        {"ab[cd]ef", type(2, 2, u"XY"), "abXY[cd]ef", "ab[XYcd]ef", "abXY[cd]ef"},
        {"ab[cd]ef", type(4, 4, u"XY"), "ab[cd]XYef", "ab[cdXY]ef", "ab[cd]XYef"},
        {"ab[cd]ef", type(3, 3, u"XY"), "ab[cXYd]ef", "ab[cXYd]ef", "ab[cXYd]ef"},
        {"ab[cd]ef", type(1, 1, u"XY"), "aXYb[cd]ef", "aXYb[cd]ef", "aXYb[cd]ef"},
        {"ab[cd]ef", type(5, 5, u"XY"), "ab[cd]eXYf", "ab[cd]eXYf", "ab[cd]eXYf"},
        // Delete or replace a part.
        {"ab[cd]ef", type(1, 3, u""), "a[d]ef", "a[d]ef", "a[d]ef"},
        {"ab[cd]ef", type(3, 5, u""), "ab[c]f", "ab[c]f", "ab[c]f"},
        {"a[bcd]e", type(2, 3, u""), "a[bd]e", "a[bd]e", "a[bd]e"},
        {"ab[cd]ef", type(1, 3, u"XY"), "aXY[d]ef", "a[XYd]ef", "aXY[d]ef"},
        {"ab[cd]ef", type(3, 5, u"XY"), "ab[c]XYf", "ab[cXY]f", "ab[c]XYf"},
        {"ab[cd]ef", type(2, 3, u"XY"), "ab[XYd]ef", "ab[XYd]ef", "ab[XYd]ef"},
        {"ab[cd]ef", type(3, 4, u"XY"), "ab[cXY]ef", "ab[cXY]ef", "ab[cXY]ef"},
        {"ab[cd]ef", type(0, 2, u"X"), "X[cd]ef", "X[cd]ef", "X[cd]ef"},
        {"ab[cd]ef", type(4, 6, u"X"), "ab[cd]X", "ab[cd]X", "ab[cd]X"},
        // Delete all of it, or more.
        {"ab[cd]ef", type(2, 4, u""), "abef", "abef", "ab[]ef"},
        {"ab[cd]ef", type(1, 5, u""), "af", "af", "a[]f"},
        {"[ab]", type(0, 2, u""), "", "", "[]"},
        // Replace all of it, or more.
        {"ab[cd]ef", type(2, 4, u"XYZ"), "abXYZef", "ab[XYZ]ef", "ab[]XYZef"},
        {"ab[cd]ef", type(1, 4, u"XYZ"), "aXYZef", "aXYZef", "a[]XYZef"},
        {"ab[cd]ef", type(2, 5, u"XYZ"), "abXYZf", "abXYZf", "ab[]XYZf"},
        {"ab[cd]ef", type(1, 5, u"X"), "aXf", "aXf", "a[]Xf"},
        // A collapsed one stays before new text, and is never lost.
        {"ab[]cd", type(2, 2, u"XY"), "ab[]XYcd", "ab[]XYcd", "ab[]XYcd"},
        {"ab[]cd", type(1, 3, u""), "a[]d", "a[]d", "a[]d"},
        {"ab[]cd", type(1, 3, u"XY"), "a[]XYd", "a[]XYd", "a[]XYd"},
        {"ab[]cd", type(1, 2, u"XY"), "aXY[]cd", "aXY[]cd", "aXY[]cd"},
        {"ab[]cd", type(2, 3, u"XY"), "ab[]XYd", "ab[]XYd", "ab[]XYd"},
        // Split.
        {"ab[cd]ef", split(1), "a|b[cd]ef", "a|b[cd]ef", "a|b[cd]ef"},
        {"ab[cd]ef", split(2), "ab|[cd]ef", "ab|[cd]ef", "ab|[cd]ef"},
        {"ab[cd]ef", split(3), "ab[c|d]ef", "refused", "ab[c|d]ef"},
        {"ab[cd]ef", split(4), "ab[cd]|ef", "ab[cd]|ef", "ab[cd]|ef"},
        {"ab[cd]ef", split(5), "ab[cd]e|f", "ab[cd]e|f", "ab[cd]e|f"},
        {"[ab]", split(0), "|[ab]", "|[ab]", "|[ab]"},
        {"[ab]", split(2), "[ab]|", "[ab]|", "[ab]|"},
        {"ab[]cd", split(2), "ab[]|cd", "ab[]|cd", "ab[]|cd"},
        // Join. A paragraph break is content.
        {"[ab]|cd", join(), "[ab]cd", "[ab]cd", "[ab]cd"},
        {"ab|[cd]", join(), "ab[cd]", "ab[cd]", "ab[cd]"},
        {"ab|[]cd", join(), "ab[]cd", "ab[]cd", "ab[]cd"},
        {"a[b|c]d", join(), "a[bc]d", "", "a[bc]d"},
        {"ab[|cd]", join(), "ab[cd]", "", "ab[cd]"},
        {"ab[|]cd", join(), "abcd", "", "ab[]cd"},
        // Text edits in a range over two paragraphs.
        {"a[b|c]d", type(1, 1, u"X"), "aX[b|c]d", "", "aX[b|c]d"},
        {"a[b|c]d", type(1, 1, u"X", 2), "a[b|c]Xd", "", "a[b|c]Xd"},
        {"a[b|c]d", type(0, 2, u"X"), "X[|c]d", "", "X[|c]d"},
        {"a[b|c]d", type(0, 1, u"", 2), "a[b|]d", "", "a[b|]d"},
        // Remove blocks.
        {"x|a[b]c|y", put(1, 1), "x|y", "x|y", "x[]|y"},
        {"a[b]c|y", put(0, 1), "y", "y", "[]y"},
        {"x|a[]b|y", put(1, 1), "x[]|y", "x[]|y", "x[]|y"},
        {"x|[ab|cd]|y", put(1, 2), "x|y", "", "x[]|y"},
        {"x[|ab|]y", put(1, 1), "x[|]y", "", "x[|]y"},
        {"x|a[b|c]d|y", put(1, 1), "x[|c]d|y", "", "x[|c]d|y"},
        {"x|a[b|c]d|y", put(2, 1), "x|a[b]|y", "", "x|a[b]|y"},
        {"x|a[b]c|y", put(1, 1, {node(100, "new")}), "x|new|y", "x|new|y", "x[]|new|y"},
        {"a[b]", put(0, 1, {node(100, "new")}), "new", "new", "[]new"},
        // Blocks that are there before and after, with another text or in another order.
        {"x|a[bcd]e|y", put(1, 1, {node(2, "abc")}), "x|a[bc]|y", "x|a[bc]|y", "x|a[bc]|y"},
        {"x|a[bcd]e|y", put(1, 1, {node(2, "a")}), "x|a|y", "x|a|y", "x|a[]|y"},
        {"x|ab[c]d|y", put(1, 1, {node(2, "a~")}), "x|a[~]|y", "x|a[~]|y", "x|a[~]|y"},
        {"x|[ab]c|y", put(1, 1, {node(2, "a~")}), "x|[a]~|y", "x|[a]~|y", "x|[a]~|y"},
        {"x|a[b]c|y", put(1, 1, {node(2, "a~")}), "x|a~|y", "x|a~|y", "x|a[]~|y"},
        {"x|ab[]c|y", put(1, 1, {node(2, "a~")}), "x|a[]~|y", "x|a[]~|y", "x|a[]~|y"},
        {"x|abc[|d]|y", put(1, 1, {node(2, "a~b")}), "x|a~[b|d]|y", "", "x|a~[b|d]|y"},
        {"x|ab[c|d]|y", put(1, 1, {node(2, "a~b")}), "x|a[~b|d]|y", "", "x|a[~b|d]|y"},
        {"x|a[b|c]d|y", put(1, 2, {node(3, "cd"), node(2, "ab")}), "x|c[d|a]b|y", "", "x|c[d|a]b|y"},
        // A fallback that the step names can reverse the ends too, also outside the changed blocks.
        {"a[b|c]d|e", put(1, 1, {}, Position{{1}, 0}), "[a]b|e", "", "[a]b|e"},
        {"a|b[c|d]e", put(1, 1, {}, Position{{3}, 2}), "a|d[e]", "", "a|d[e]"},
        {"a|b[c]d|e", put(1, 1, {}, Position{{3}, 1}), "a|e", "a|e", "a|e[]"},
    };
    for (const Case& each : cases) {
        check(each.before, AnchorKind::Bookmark, each.step, each.bookmark);
        check(each.before, AnchorKind::CommentRange, each.step, each.bookmark);
        check(each.before, AnchorKind::OpaqueRange, each.step, each.opaque);
        if (parse(each.before).texts.size() == 1 || !each.wrapper.empty())
            check(each.before, AnchorKind::InlineWrapper, each.step, each.wrapper);
    }
}

TEST_CASE("inline wrappers that were apart stay apart, and nested ones stay nested") {
    struct Case {
        std::string before = {};
        Step step = SetPart{};
        std::string after = {};
    };
    const std::vector<Case> cases{
        // Apart. New text between two belongs to the first.
        {"[ab](cd)", type(2, 2, u"XY"), "[abXY](cd)"},
        {"(ab)[cd]", type(2, 2, u"XY"), "(abXY)[cd]"}, // whatever their IDs
        {"[ab](cd)", type(1, 3, u"XY"), "[aXY](d)"},
        {"[ab](cd)", type(1, 3, u""), "[a](d)"},
        {"[ab]cd(ef)", type(1, 5, u"XY"), "[aXY](f)"},
        {"[ab](c){de}", type(1, 4, u"XY"), "[aXY]{e}"},
        {"[ab](cd)", type(2, 4, u"XY"), "[ab](XY)"},
        {"[ab](cd)", type(0, 2, u"XY"), "[XY](cd)"},
        {"[ab](cd)", type(1, 4, u"XY"), "[aXY]"},
        {"[ab](cd)", type(0, 3, u"XY"), "(XYd)"},
        {"[ab](cd)", split(2), "[ab]|(cd)"},
        {"[ab]|(cd)", join(), "[ab](cd)"},
        // Collapsed ones next to others.
        {"[ab]()cd", type(2, 2, u"XY"), "[abXY]()cd"},
        {"[ab](){cd}", type(2, 2, u"XY"), "[abXY](){cd}"},
        {"[ab]c()d", type(1, 4, u"XY"), "[aXY]()"},
        {"()[ab]", type(0, 0, u"XY"), "()[XYab]"},
        {"[]()ab", type(0, 0, u"XY"), "[]()XYab"},
        {"a()[bc]", split(1), "a()|[bc]"},
        // Nested.
        {"([ab]c)", type(0, 0, u"XY"), "([XYab]c)"},
        {"(a[bc])", type(3, 3, u"XY"), "(a[bcXY])"},
        {"(a[bc]d)e", type(2, 5, u"XY"), "(a[bXY])"},
        {"(a[bc]d)", type(1, 3, u"XY"), "(a[XY]d)"},
        {"(a[bc]d)", type(1, 3, u""), "(ad)"},
        {"(a[bc]d)", type(0, 4, u"XY"), "(XY)"},
        {"([ab])", type(0, 2, u"XY"), "([XY])"},
        {"(a[]b)", type(0, 2, u"XY"), "([]XY)"},
        {"(ab[])c", type(2, 2, u"XY"), "(abXY[])c"},
        {"{[ab](cd)}", type(1, 3, u"XY"), "{[aXY](d)}"},
        {"([ab]c)", split(0), "|([ab]c)"},
        {"(a[bc])", split(3), "(a[bc])|"},
        {"(a[bc])d", split(1), "refused"},
    };
    for (const Case& each : cases)
        check(each.before, AnchorKind::InlineWrapper, each.step, each.after);
}

TEST_CASE("anchors that overlap one deleted range all return, with their names") {
    Document d =
        document("a[b(c]d{ef)}g", {AnchorKind::Bookmark, AnchorKind::Bookmark, AnchorKind::CommentRange});
    AnchorRecord renamed = d.anchors->at(1);
    renamed.payload = ref(AnchorPayload{u"second", {}, {}});
    d.anchors = ref(AnchorTable({d.anchors->at(0), renamed, d.anchors->at(2)}));
    const Document original = d;

    const Result<Applied> applied = applyStep(d, type(1, 6, u""));
    REQUIRE(applied.ok());
    CHECK(d.anchors->size() == 0);
    CHECK(d.comments->find({1}) != nullptr); // its thread stays
    REQUIRE(undoStep(d, applied.value()).ok());
    CHECK(d == original);
    CHECK(d.anchors->at(1).payload->name == u"second");
}

TEST_CASE("a step that changes no anchor keeps the very table") {
    const Document original = document("a[b(c]d)e|f", {});
    Paragraph formatted = p({r(u"abcde", bold())});
    const std::vector<Step> steps{
        type(5, 5, u"XY"),
        type(0, 1, u"X", 2),
        SetRuns{{1}, 0, 5, formatted.runs},
        SetBlockAttrs{{1}, ParagraphAttrs{}},
        put(1, 0, {node(100, "new")}),
        put(1, 1, {node(100, "new")}),
        SetPart{ref(DocSettings{})},
    };
    for (const Step& step : steps) {
        INFO("step of kind " << step.index());
        Document d = original;
        const Result<Applied> applied = applyStep(d, step);
        REQUIRE(applied.ok());
        CHECK(applied.value().anchors.empty());
        CHECK(d.anchors == original.anchors);
        REQUIRE(undoStep(d, applied.value()).ok());
        CHECK(d == original);
        CHECK(d.anchors == original.anchors);
        REQUIRE(redoStep(d, applied.value()).ok());
        CHECK(d.anchors == original.anchors);
    }
}

TEST_CASE("undo does not move an anchor that the step had left alone") {
    // Typing before a collapsed bookmark at the end of a replaced range moves it back to a place that the
    // mapping of the inverse would not find.
    Document d = document("ab()[cd]", {});
    const Document original = d;
    std::vector<Applied> history;
    for (const Step& step : {type(1, 3, u"X"), type(1, 1, u"YZ"), type(0, 4, u"")}) {
        Result<Applied> applied = applyStep(d, step);
        REQUIRE(applied.ok());
        history.push_back(std::move(applied).value());
    }
    const Document last = d;
    for (std::size_t i = history.size(); i-- > 0;)
        REQUIRE(undoStep(d, history[i]).ok());
    CHECK(d == original);
    for (const Applied& each : history)
        REQUIRE(redoStep(d, each).ok());
    CHECK(d == last);
}

TEST_CASE("undo and redo that fail change nothing") {
    Document d = document("a[b]c", {});
    const Result<Applied> applied = applyStep(d, type(1, 2, u""));
    REQUIRE(applied.ok());
    const Document other = document("|[a]", {}); // the wrong document: its first paragraph is empty
    Document working = other;
    CHECK_FALSE(undoStep(working, Applied{{}, type(3, 4, u""), {}, applied.value().anchors}).ok());
    CHECK_FALSE(redoStep(working, applied.value()).ok());
    CHECK(working.stories == other.stories);
    CHECK(working.anchors == other.anchors);
}

TEST_CASE("anchors go with a story that is removed, and move to the start of one that is replaced") {
    using enum AnchorKind;
    Paragraph line = p(u"abc");
    line.id = {7};
    const Document empty = document("body", {});
    Document d =
        withStory(empty, Story{{3}, StoryKind::Header, BlockList(std::vector<Block>{ref(line)}), {}});
    std::vector<AnchorRecord> records;
    for (const AnchorKind kind : {Bookmark, CommentRange, InlineWrapper, OpaqueRange}) {
        records.push_back(record(records.size() + 1, kind, {{7}, 1}, {{7}, 2}));
        records.push_back(record(records.size() + 1, kind, {{7}, 3}, {{7}, 3}));
    }
    records.push_back(record(9, Bookmark, {{1}, 1}, {{1}, 2})); // elsewhere
    d.anchors = ref(AnchorTable(records));
    const Document original = d;
    REQUIRE(validate(d).empty());

    const auto run = [&](const Step& step) {
        d = original;
        const Result<Applied> applied = applyStep(d, step);
        REQUIRE(applied.ok());
        CHECK(validate(d).empty());
        const Document changed = d;
        REQUIRE(undoStep(d, applied.value()).ok());
        CHECK(d == original);
        REQUIRE(redoStep(d, applied.value()).ok());
        CHECK(d == changed);
    };
    run(SetPart{RemoveStory{{3}}});
    REQUIRE(d.anchors->size() == 1);
    CHECK(d.anchors->at(0) == records.back());

    Story replaced = *original.stories->find({3});
    line.id = {100};
    replaced.blocks = BlockList(std::vector<Block>{ref(line)});
    run(SetPart{SetStory{ref(replaced)}});
    for (const Anchor& anchor : d.anchors->anchors())
        if (anchor.id != AnchorId{9})
            CHECK(std::pair(anchor.start, anchor.end) == std::pair(Position{{100}, 0}, Position{{100}, 0}));
    CHECK(d.anchors->size() == 6); // the three ranges that lost their content are gone
}

TEST_CASE("setting an anchor adds, changes, renames and removes it") {
    using enum AnchorKind;
    const Document original = document("a[bc]d|e", {});
    const auto run = [&](const SetAnchor& step) {
        Document d = original;
        const Result<Applied> applied = applyStep(d, step);
        REQUIRE(applied.ok());
        CHECK(d.anchors->find(step.id) == step.record);
        CHECK(d.stories == original.stories);
        CHECK(applied.value().mapping.map({{1}, 2}, Gravity::After) == Mapped{{{1}, 2}, false});
        REQUIRE(applied.value().anchors.size() == 1);
        const AnchorPatch& patch = applied.value().anchors.front();
        CHECK(patch.id == step.id);
        CHECK(patch.before == original.anchors->find(step.id));
        CHECK(patch.after == step.record);

        Document undone = d;
        REQUIRE(undoStep(undone, applied.value()).ok());
        CHECK(undone == original);
        REQUIRE(redoStep(undone, applied.value()).ok());
        CHECK(undone == d);
        REQUIRE(applyStep(d, applied.value().inverse).ok()); // nothing maps, so this works as well
        CHECK(d == original);
        return undone;
    };
    const Document added = run({{7}, record(7, CommentRange, {{1}, 3}, {{2}, 1})});
    CHECK(added.anchors->size() == 2);
    run({{1}, record(1, Bookmark, {{1}, 0}, {{1}, 0})});
    run({{1}, record(1, InlineWrapper, {{1}, 0}, {{1}, 4})});
    AnchorRecord renamed = original.anchors->at(0);
    renamed.payload = ref(AnchorPayload{u"other", {}, {}});
    CHECK(run({{1}, renamed}).anchors->at(0).payload == renamed.payload);
    CHECK(run({{1}, {}}).anchors->size() == 0);

    // The same again is no change.
    Document same = original;
    const Result<Applied> applied = applyStep(same, SetAnchor{{1}, original.anchors->at(0)});
    REQUIRE(applied.ok());
    CHECK(applied.value().anchors.empty());
    CHECK(same.anchors == original.anchors);
}

TEST_CASE("setting an anchor that cannot be there fails and changes nothing") {
    using enum AnchorKind;
    Document d = document("a[b~]|c", {});
    Table grid = table(row(cell(p(u"x"))));
    grid.id = {20};
    Row line = *grid.rows.front();
    line.id = {21};
    Cell box = *line.cells.front();
    box.id = {22};
    box.children = BlockList(std::vector{node(23, "x")});
    line.cells = {ref(box)};
    grid.rows = {ref(line)};
    d = withBody(d, body(d).insert(2, std::vector<Block>{ref(grid), node(24, "")}));
    REQUIRE(validate(d).empty());
    const auto fails = [&d](const SetAnchor& step) {
        Document working = d;
        const Result<Applied> applied = applyStep(working, step);
        return !applied.ok() && working.anchors == d.anchors && working.stories == d.stories;
    };
    const auto range = [](Position start, Position end, AnchorKind kind = Bookmark) {
        return SetAnchor{{7}, record(7, kind, start, end)};
    };
    CHECK_FALSE(fails(range({{1}, 0}, {{23}, 1})));
    CHECK(fails(range({{1}, 0}, {{9}, 0}))); // no such paragraph
    CHECK(fails(range({{9}, 0}, {{1}, 0})));
    CHECK(fails(range({{1}, 0}, {{20}, 0}))); // a table
    CHECK(fails(range({{2}, 0}, {{2}, 2})));  // past the end
    CHECK(fails(range({{1}, 3}, {{1}, 4})));  // inside a pair
    CHECK(fails(range({{1}, 0}, {{1}, 3})));
    CHECK(fails(range({{1}, 0}, {{50}, 0}))); // another story
    CHECK(fails(range({{1}, 2}, {{1}, 1})));  // reversed
    CHECK(fails(range({{2}, 0}, {{1}, 1})));
    CHECK(fails(range({{24}, 0}, {{23}, 0})));
    CHECK(fails(range({{1}, 0}, {{2}, 1}, InlineWrapper))); // over two paragraphs
    CHECK(fails({{7}, {}}));                                // removes nothing
    CHECK(fails({{8}, record(7, Bookmark, {{1}, 0}, {{1}, 0})}));
    CHECK(fails({{}, record(0, Bookmark, {{1}, 0}, {{1}, 0})}));
    CHECK(fails({{7}, AnchorRecord{{{7}, Bookmark, {{1}, 0}, {{1}, 0}}, nullptr}}));
}

TEST_CASE("the table of anchors is set as a whole, and each change of it is known") {
    using enum AnchorKind;
    const Document original = document("a[bc]d|e", {});
    Document d = original;
    for (const std::uint64_t id : {3U, 5U, 9U})
        REQUIRE(applyStep(d, SetAnchor{{id}, record(id, Bookmark, {{1}, 0}, {{2}, 1})}).ok());
    const Document before = d;
    const AnchorRecord kept = d.anchors->at(0);
    const AnchorRecord moved = record(5, Bookmark, {{1}, 1}, {{1}, 1});
    const AnchorRecord added = record(7, InlineWrapper, {{2}, 0}, {{2}, 1});
    const auto table = ref(AnchorTable({kept, moved, added, before.anchors->at(3)}));
    const Result<Applied> applied = applyStep(d, SetPart{table});
    REQUIRE(applied.ok());
    CHECK(d.anchors == table);
    CHECK(d.stories == before.stories);
    CHECK(applied.value().mapping.map({{1}, 2}, Gravity::After) == Mapped{{{1}, 2}, false});
    const std::vector<AnchorPatch>& patches = applied.value().anchors;
    REQUIRE(patches.size() == 3); // the others are as they were
    const std::uint64_t ids[] = {3, 5, 7};
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(patches[i].id == AnchorId{ids[i]});
        CHECK(patches[i].before == before.anchors->find({ids[i]}));
        CHECK(patches[i].after == table->find({ids[i]}));
    }
    const Document after = d;
    REQUIRE(undoStep(d, applied.value()).ok());
    CHECK(d == before);
    REQUIRE(redoStep(d, applied.value()).ok());
    CHECK(d == after);
    REQUIRE(applyStep(d, applied.value().inverse).ok());
    CHECK(d == before);

    const auto fails = [&before](const Ref<AnchorTable>& bad) {
        Document working = before;
        return !applyStep(working, SetPart{bad}).ok() && working.anchors == before.anchors;
    };
    CHECK(fails(nullptr));
    CHECK(fails(ref(AnchorTable({kept, record(5, Bookmark, {{9}, 0}, {{9}, 0})}))));      // no paragraph
    CHECK(fails(ref(AnchorTable({kept, record(5, Bookmark, {{2}, 1}, {{1}, 0})}))));      // reversed
    CHECK(fails(ref(AnchorTable({kept, record(5, InlineWrapper, {{1}, 0}, {{2}, 1})})))); // two paragraphs
    CHECK(fails(ref(AnchorTable({moved, moved}))));                                       // the same ID
    CHECK(fails(ref(AnchorTable({record(0, Bookmark, {{1}, 0}, {{1}, 0})}))));            // none
    CHECK(fails(ref(AnchorTable({AnchorRecord{moved.anchor, nullptr}}))));
}
