#include "core/edit/step.h"

#include "core/model/validate.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

constexpr std::uint32_t pastEnd = 1000;

const Paragraph& paragraph(const Document& document, std::uint64_t id) {
    return *paragraphsOf(document).at({id});
}

// Applies a valid step, and checks that the result is valid and that the inverse gives the original back.
Applied apply(Document& document, const Step& step) {
    const Document before = document;
    const Result<Applied> applied = applyStep(document, step);
    REQUIRE(applied.ok());
    CHECK(validate(document).empty());
    CHECK(applied.value().anchors.empty());

    Document undone = document;
    const Result<Applied> undo = applyStep(undone, applied.value().inverse);
    REQUIRE(undo.ok());
    CHECK(undone == before);

    Document redone = undone;
    REQUIRE(applyStep(redone, applied.value().step).ok());
    CHECK(redone == document);
    return applied.value();
}

// Whether the step fails and leaves the very same document.
bool rejects(const Document& document, const Step& step) {
    Document working = document;
    const Result<Applied> applied = applyStep(working, step);
    return !applied.ok() && !applied.error().message.empty() && working.stories == document.stories &&
           working.anchors == document.anchors;
}

// Checks where one position goes, under both gravities.
void checkMap(const Applied& applied, Position from, Position before, Position after, bool deleted = false) {
    INFO("block " << from.block.value << ", offset " << from.offset);
    CHECK(applied.mapping.map(from, Gravity::Before) == Mapped{before, deleted});
    CHECK(applied.mapping.map(from, Gravity::After) == Mapped{after, deleted});
}
void checkMap(const Applied& applied, Position from, Position to) { checkMap(applied, from, to, to); }

void checkIdentity(const Applied& applied, BlockId block, std::uint32_t length) {
    for (std::uint32_t offset = 0; offset <= length; ++offset)
        checkMap(applied, {block, offset}, {block, offset});
}

std::vector<std::uint32_t> ends(const Paragraph& paragraph) {
    std::vector<std::uint32_t> result;
    result.reserve(paragraph.runs.size());
    for (const Run& run : paragraph.runs)
        result.push_back(run.end);
    return result;
}
using Ends = std::vector<std::uint32_t>;

Run upTo(std::uint32_t end) {
    Run run;
    run.end = end;
    return run;
}
Run withoutProps(std::uint32_t end) {
    Run run = upTo(end);
    run.props = nullptr;
    return run;
}

ParagraphAttrs attrs(std::string style) {
    ParagraphAttrs result;
    ParagraphProps props;
    props.style = std::move(style);
    result.props = ref(props);
    return result;
}

} // namespace

// --- ReplaceText

TEST_CASE("replacing text changes text, runs and objects and maps positions") {
    Document d = doc(p({r(u"ab"), r(u"cde", bold()), obj(Break{}), r(u"f")}), p(u"other"));
    const Applied applied =
        apply(d, ReplaceText{{1}, 1, 4, slice({r(u"X"), obj(Break{BreakKind::Column}), r(u"YZ", bold())})});
    CHECK(paragraph(d, 1) == [] {
        Paragraph expected =
            p({r(u"aX"), obj(Break{BreakKind::Column}), r(u"YZe", bold()), obj(Break{}), r(u"f")});
        expected.id = {1};
        return expected;
    }());
    checkMap(applied, {{1}, 0}, {{1}, 0});
    checkMap(applied, {{1}, 1}, {{1}, 1});
    checkMap(applied, {{1}, 2}, {{1}, 1}, {{1}, 5}, true);
    checkMap(applied, {{1}, 4}, {{1}, 5});
    checkMap(applied, {{1}, 6}, {{1}, 7});
    checkMap(applied, {{2}, 2}, {{2}, 2});
}

TEST_CASE("inserting maps the insertion point by gravity") {
    Document d = doc(p(u"ab"));
    const Applied applied = apply(d, ReplaceText{{1}, 1, 1, slice({r(u"xyz")})});
    CHECK(paragraph(d, 1).text == u"axyzb");
    CHECK(ends(paragraph(d, 1)) == Ends{5});
    checkMap(applied, {{1}, 0}, {{1}, 0});
    checkMap(applied, {{1}, 1}, {{1}, 1}, {{1}, 4});
    checkMap(applied, {{1}, 2}, {{1}, 5});
}

TEST_CASE("text can be typed into an empty paragraph and all of it deleted again") {
    Document d = doc(p());
    apply(d, ReplaceText{{1}, 0, 0, slice({r(u"new", bold())})});
    CHECK(paragraph(d, 1).text == u"new");
    apply(d, ReplaceText{{1}, 0, 3, {}});
    CHECK(paragraph(d, 1).runs.empty());
    apply(d, ReplaceText{{1}, 0, 0, {}});
}

TEST_CASE("deleting what separates equal runs merges them, and undo splits them again") {
    Document d = doc(p({r(u"aa"), r(u"bb", bold()), r(u"cc")}));
    apply(d, ReplaceText{{1}, 2, 4, {}});
    CHECK(ends(paragraph(d, 1)) == Ends{4});
}

TEST_CASE("inserting other formatting splits a run, and undo merges it again") {
    Document d = doc(p(u"aabb"));
    const Applied applied = apply(d, ReplaceText{{1}, 2, 2, slice({r(u"x", bold())})});
    CHECK(ends(paragraph(d, 1)) == Ends{2, 3, 5});
    REQUIRE(applyStep(d, applied.inverse).ok());
    CHECK(ends(paragraph(d, 1)) == Ends{4});
}

TEST_CASE("equal neighbours inside a slice are merged") {
    Document d = doc(p(u"ab"));
    InlineSlice loose{u"xy", {upTo(1), upTo(2)}, {}};
    apply(d, ReplaceText{{1}, 1, 1, loose});
    CHECK(ends(paragraph(d, 1)) == Ends{4});
}

TEST_CASE("runs of separate but equal links are not merged") {
    const auto linked = [](std::u16string text) {
        Piece piece = r(std::move(text));
        piece.run.link = ref(Link{u"https://example.org", {}, {}});
        return piece;
    };
    Document d = doc(p({linked(u"aa"), r(u"-"), linked(u"bb")}));
    apply(d, ReplaceText{{1}, 2, 3, {}});
    CHECK(ends(paragraph(d, 1)) == Ends{2, 4});
}

TEST_CASE("illegal characters are replaced one for one and object characters stay") {
    Document d = doc(p(u"ab"));
    std::u16string text = u"\u0001\uFFFC\uFFFE\U0001F469";
    text += char16_t(0xD83D);
    apply(d, ReplaceText{{1}, 1, 1, {text, {upTo(6)}, {ref(Break{})}}});
    CHECK(paragraph(d, 1).text == u"a\uFFFD\uFFFC\uFFFD\U0001F469\uFFFDb");
}

TEST_CASE("replacing text rejects a range that is not there") {
    const Document d = doc(p(u"a\U0001F469b"), table(row(cell(p()))));
    CHECK(rejects(d, ReplaceText{{99}, 0, 0, {}}));
    CHECK(rejects(d, ReplaceText{{0}, 0, 0, {}}));
    for (const std::uint64_t id : {2U, 3U, 4U}) // table, row, cell
        CHECK(rejects(d, ReplaceText{{id}, 0, 0, {}}));
    CHECK(rejects(d, ReplaceText{{1}, 0, 5, {}}));
    CHECK(rejects(d, ReplaceText{{1}, pastEnd, pastEnd, {}}));
    CHECK(rejects(d, ReplaceText{{1}, 3, 1, {}}));
    CHECK(rejects(d, ReplaceText{{1}, 2, 3, {}})); // inside the pair
    CHECK(rejects(d, ReplaceText{{1}, 0, 2, {}}));
    CHECK_FALSE(rejects(d, ReplaceText{{1}, 1, 3, {}}));
}

TEST_CASE("replacing text rejects a slice that does not fit together") {
    const Document d = doc(p(u"ab"));
    const auto rejected = [&d](InlineSlice slice) {
        return rejects(d, ReplaceText{{1}, 1, 1, std::move(slice)});
    };
    CHECK(rejected({u"xy", {}, {}}));
    CHECK(rejected({u"xy", {upTo(1)}, {}}));
    CHECK(rejected({u"xy", {upTo(3)}, {}}));
    CHECK(rejected({u"xy", {upTo(0), upTo(2)}, {}}));
    CHECK(rejected({u"xy", {upTo(2), upTo(1), upTo(2)}, {}}));
    CHECK(rejected({u"", {upTo(0)}, {}}));
    CHECK(rejected({u"\U0001F469", {upTo(1), upTo(2)}, {}}));
    CHECK(rejected({u"xy", {withoutProps(2)}, {}}));
    CHECK(rejected({u"\uFFFC", {upTo(1)}, {}}));
    CHECK(rejected({u"x", {upTo(1)}, {ref(Break{})}}));
    CHECK(rejected({u"\uFFFC", {upTo(1)}, {Ref<Image>()}}));
}

TEST_CASE("the length of a paragraph has a limit") {
    constexpr std::size_t most = std::numeric_limits<std::uint32_t>::max();
    CHECK(fitsParagraph(most, 0));
    CHECK(fitsParagraph(most - 5, 5));
    CHECK_FALSE(fitsParagraph(most, 1));
    CHECK_FALSE(fitsParagraph(1, most));
    CHECK_FALSE(fitsParagraph(5, std::numeric_limits<std::size_t>::max()));
}

// --- SetRuns

TEST_CASE("setting runs changes only attributes and moves no position") {
    Document d = doc(p({r(u"abc"), r(u"def", bold())}));
    const Applied applied = apply(d, SetRuns{{1}, 1, 4, slice({r(u"x", bold()), r(u"yz")}).runs});
    CHECK(paragraph(d, 1).text == u"abcdef");
    CHECK(ends(paragraph(d, 1)) == Ends{1, 2, 4, 6});
    checkIdentity(applied, {1}, 6);
}

TEST_CASE("setting runs merges at both seams, and undo brings the seams back") {
    Document d = doc(p({r(u"ab", bold()), r(u"cd"), r(u"ef", bold())}));
    apply(d, SetRuns{{1}, 2, 4, slice({r(u"xy", bold())}).runs});
    CHECK(ends(paragraph(d, 1)) == Ends{6});
}

TEST_CASE("setting no runs on an empty range is allowed") {
    Document d = doc(p(u"ab"), p());
    apply(d, SetRuns{{1}, 1, 1, {}});
    apply(d, SetRuns{{2}, 0, 0, {}});
}

TEST_CASE("setting runs rejects wrong ranges and runs that do not cover it") {
    const Document d = doc(p(u"a\U0001F469b"));
    CHECK(rejects(d, SetRuns{{99}, 0, 1, {upTo(1)}}));
    CHECK(rejects(d, SetRuns{{1}, 0, 5, {upTo(5)}}));
    CHECK(rejects(d, SetRuns{{1}, 3, 1, {}}));
    CHECK(rejects(d, SetRuns{{1}, 4, 1, {}})); // nothing after 4, so the empty runs would fit
    CHECK(rejects(d, SetRuns{{1}, 0, 2, {upTo(2)}}));
    CHECK(rejects(d, SetRuns{{1}, 0, 4, {upTo(2), upTo(4)}})); // a run ends inside the pair
    CHECK(rejects(d, SetRuns{{1}, 0, 4, {upTo(3)}}));
    CHECK(rejects(d, SetRuns{{1}, 0, 4, {upTo(5)}}));
    CHECK(rejects(d, SetRuns{{1}, 0, 4, {}}));
    CHECK(rejects(d, SetRuns{{1}, 1, 1, {upTo(1)}}));
    CHECK(rejects(d, SetRuns{{1}, 0, 1, {withoutProps(1)}}));
}

// --- ReplaceObject

TEST_CASE("replacing an object changes that one and moves no position") {
    Document d = doc(p({obj(Break{}), r(u"a"), obj(Break{}), obj(Break{})}));
    const Applied applied = apply(d, ReplaceObject{{1}, 2, ref(Break{BreakKind::Column})});
    const std::vector<InlineObject> expected{ref(Break{}), ref(Break{BreakKind::Column}), ref(Break{})};
    CHECK(paragraph(d, 1).objects == expected);
    checkIdentity(applied, {1}, 4);
}

TEST_CASE("replacing an object rejects a place without one and a null object") {
    const Document d = doc(p({obj(Break{}), r(u"a")}));
    CHECK(rejects(d, ReplaceObject{{99}, 0, ref(Break{})}));
    CHECK(rejects(d, ReplaceObject{{1}, 1, ref(Break{})}));
    CHECK(rejects(d, ReplaceObject{{1}, 2, ref(Break{})}));
    CHECK(rejects(d, ReplaceObject{{1}, pastEnd, ref(Break{})}));
    CHECK(rejects(d, ReplaceObject{{1}, 0, Ref<Break>()}));
}

// --- SplitParagraph

TEST_CASE("a split shares out content and attributes, and undo restores the very node") {
    Paragraph original = p({r(u"ab"), obj(Break{}), r(u"cd", bold()), obj(Break{BreakKind::Column})});
    original.props = attrs("Old").props;
    Document d = doc(original, p(u"next"));
    const Document before = d;
    ParagraphAttrs second = attrs("Second");
    second.mark.sectionBreak = ref(SectionProps{});
    const Applied applied = apply(d, SplitParagraph{{1}, 4, attrs("First"), second, {9}});

    REQUIRE(body(d).size() == 3);
    Paragraph first = p({r(u"ab"), obj(Break{}), r(u"c", bold())});
    first.id = {1};
    first.props = attrs("First").props;
    CHECK(get<Paragraph>(body(d), 0) == first);
    Paragraph rest = p({r(u"d", bold()), obj(Break{BreakKind::Column})});
    rest.id = {9};
    rest.props = second.props;
    rest.mark = second.mark;
    CHECK(get<Paragraph>(body(d), 1) == rest);

    checkMap(applied, {{1}, 3}, {{1}, 3});
    checkMap(applied, {{1}, 4}, {{1}, 4}, {{9}, 0});
    checkMap(applied, {{1}, 6}, {{9}, 2});
    checkMap(applied, {{2}, 0}, {{2}, 0});

    REQUIRE(applyStep(d, applied.inverse).ok());
    CHECK(sameNode(body(d).at(0), body(before).at(0)));
}

TEST_CASE("a split at either end leaves an empty paragraph there") {
    for (const std::uint32_t offset : {0U, 2U}) {
        Document d = doc(p(u"ab"));
        const Applied applied = apply(d, SplitParagraph{{1}, offset, {}, {}, {9}});
        CHECK(paragraph(d, 1).text.size() == offset);
        CHECK(paragraph(d, 9).text.size() == 2 - offset);
        checkMap(applied, {{1}, offset}, {{1}, offset}, {{9}, 0});
    }
}

TEST_CASE("a split rejects a wrong place, a used ID and missing properties") {
    const Document d = doc(p(u"a\U0001F469"), table(row(cell(p()))), story(StoryKind::Header, p()));
    CHECK(rejects(d, SplitParagraph{{99}, 0, {}, {}, {9}}));
    CHECK(rejects(d, SplitParagraph{{2}, 0, {}, {}, {9}}));
    CHECK(rejects(d, SplitParagraph{{1}, 4, {}, {}, {9}}));
    CHECK(rejects(d, SplitParagraph{{1}, 2, {}, {}, {9}}));
    for (std::uint64_t used = 0; used <= 6; ++used) // 0 is no ID; then every kind of node, two stories
        CHECK(rejects(d, SplitParagraph{{1}, 1, {}, {}, {used}}));
    ParagraphAttrs noProps;
    noProps.props = nullptr;
    ParagraphAttrs noMarkProps;
    noMarkProps.mark.props = nullptr;
    for (const ParagraphAttrs& broken : {noProps, noMarkProps}) {
        CHECK(rejects(d, SplitParagraph{{1}, 1, broken, {}, {9}}));
        CHECK(rejects(d, SplitParagraph{{1}, 1, {}, broken, {9}}));
    }
}

// --- JoinParagraphs

TEST_CASE("a join appends the second paragraph, and undo gives back the very nodes") {
    const auto info = ref(RevisionInfo{u"Ann", "2026"});
    Paragraph second = p({r(u"c", bold()), obj(Break{})});
    second.props = attrs("Second").props;
    second.propsChange = ref(PropsChange<ParagraphProps>{info, ref(ParagraphProps{})});
    second.mark.marks = ref(RevisionMarks{ChangeMark{info, {}}, {}, {}});
    second.mark.props = ref(bold());
    Document d = doc(p({obj(Break{BreakKind::Column}), r(u"b", bold())}), second, p(u"next"));
    const Document before = d;
    const Applied applied = apply(d, JoinParagraphs{{1}, {2}, attrs("Joined")});

    REQUIRE(body(d).size() == 2);
    Paragraph joined = p({obj(Break{BreakKind::Column}), r(u"bc", bold()), obj(Break{})});
    joined.id = {1};
    joined.props = attrs("Joined").props;
    CHECK(get<Paragraph>(body(d), 0) == joined);

    checkMap(applied, {{1}, 2}, {{1}, 2});
    checkMap(applied, {{2}, 0}, {{1}, 2});
    checkMap(applied, {{2}, 2}, {{1}, 4});
    checkMap(applied, {{3}, 1}, {{3}, 1});

    REQUIRE(applyStep(d, applied.inverse).ok());
    CHECK(sharesNodes(body(d), body(before)));
}

TEST_CASE("empty paragraphs can be joined") {
    Document d = doc(p(), p(), p(u"a"));
    apply(d, JoinParagraphs{{1}, {2}, {}});
    apply(d, JoinParagraphs{{1}, {3}, {}});
    CHECK(paragraph(d, 1).text == u"a");
}

TEST_CASE("a join takes only the next paragraph in the same parent") {
    // 1 a, 2 b, 3 wrapper(4 c), 5 d, 6 table(7 row(8 cell(9), 10 cell(11))), 12 e; story 2: 13
    const Document d = doc(p(u"a"), p(u"b"), wrapper(p(u"c")), p(u"d"), table(row(cell(p()), cell(p()))),
                           p(u"e"), story(StoryKind::Header, p()));
    const auto rejected = [&d](std::uint64_t first, std::uint64_t second) {
        return rejects(d, JoinParagraphs{{first}, {second}, {}});
    };
    CHECK_FALSE(rejected(1, 2));
    CHECK(rejected(2, 1));
    CHECK(rejected(1, 1));
    CHECK(rejected(1, 5));
    CHECK(rejected(2, 3));   // the next block is no paragraph
    CHECK(rejected(2, 4));   // into a container
    CHECK(rejected(4, 5));   // out of one
    CHECK(rejected(9, 11));  // two cells
    CHECK(rejected(12, 13)); // two stories
    CHECK(rejected(3, 5));
    CHECK(rejected(1, 99));
    CHECK(rejected(99, 1));
    ParagraphAttrs broken;
    broken.props = nullptr;
    CHECK(rejects(d, JoinParagraphs{{1}, {2}, broken}));
}

// --- All steps

TEST_CASE("old nodes that do not match are not put in place") {
    Document d = doc(p(u"ab"), p(u"cd"));
    Paragraph other = p(u"other");
    other.id = {1};
    apply(d, JoinParagraphs{{1}, {2}, {}, ref(other)});
    CHECK(paragraph(d, 1).text == u"abcd");
    apply(d, SplitParagraph{{1}, 2, {}, {}, {2}, ref(other), ref(other)});
    CHECK(paragraph(d, 1).text == u"ab");
    CHECK(paragraph(d, 2).text == u"cd");
}

TEST_CASE("an old node that shares less with its neighbours than the result is not put in place") {
    const auto separate = [](Paragraph paragraph) { // equal, but with pointers of its own
        paragraph.props = ref(ParagraphProps(*paragraph.props));
        if (paragraph.propsChange)
            paragraph.propsChange = ref(PropsChange<ParagraphProps>{
                ref(RevisionInfo(*paragraph.propsChange->info)), paragraph.propsChange->old});
        paragraph.mark.props = ref(RunProps(*paragraph.mark.props));
        if (paragraph.mark.marks)
            paragraph.mark.marks = ref(RevisionMarks{
                ChangeMark{ref(RevisionInfo(*paragraph.mark.marks->inserted->info)), {}}, {}, {}});
        for (Run& run : paragraph.runs)
            run.link = run.link ? ref(Link(*run.link)) : nullptr;
        return ref(std::move(paragraph));
    };
    const auto info = ref(RevisionInfo{u"Ann", "2026"});
    ParagraphAttrs first;
    first.mark.marks = ref(RevisionMarks{ChangeMark{info, {}}, {}, {}});
    ParagraphAttrs second;
    second.propsChange = ref(PropsChange<ParagraphProps>{info, ref(ParagraphProps{})});
    Piece linked = r(u"link");
    linked.run.link = ref(Link{u"https://example.org", {}, {}});

    const Document original = doc(p({linked}));
    Document expected = original;
    apply(expected, SplitParagraph{{1}, 2, first, second, {2}});
    const Paragraph& one = paragraph(expected, 1);
    const Paragraph& two = paragraph(expected, 2);
    REQUIRE(*separate(one) == one);
    REQUIRE(*separate(two) == two);

    // Each half alone, so that the other one keeps what they share.
    Document d = original;
    apply(d, SplitParagraph{{1}, 2, first, second, {2}, separate(one), {}});
    CHECK(d == expected);
    CHECK(paragraph(d, 1).runs[0].link == paragraph(d, 2).runs[0].link);
    d = original;
    apply(d, SplitParagraph{{1}, 2, first, second, {2}, {}, separate(two)});
    CHECK(d == expected);
    CHECK(paragraph(d, 2).propsChange == second.propsChange); // the very same pointer
    CHECK(paragraph(d, 1).runs[0].link == paragraph(d, 2).runs[0].link);

    // Only the link differs, which no comparison of blocks sees.
    Paragraph otherLink = two;
    otherLink.runs[0].link = ref(Link(*linked.run.link));
    d = original;
    apply(d, SplitParagraph{{1}, 2, first, second, {2}, {}, ref(otherLink)});
    CHECK(paragraph(d, 1).runs[0].link == paragraph(d, 2).runs[0].link);
}

TEST_CASE("steps reach nested paragraphs and share everything they do not touch") {
    // 1 table(2 row(3 cell(4)), 5 row(6 cell(7), 8 cell(9 wrapper(10, 11)))), 12; story 2: 13
    Table grid = table(row(cell(p(u"a"))), row(cell(p(u"b")), cell(wrapper(p(u"cd"), p(u"e")))));
    grid.grid.assign(2, fromPoints(72));
    Document d = doc(grid, p(u"f"), story(StoryKind::Header, p(u"g")));
    const Document before = d;
    const std::vector<Step> steps{
        ReplaceText{{10}, 1, 1, slice({r(u"x")})},
        SplitParagraph{{10}, 1, {}, {}, {20}},
        JoinParagraphs{{20}, {11}, {}},
    };
    for (const Step& step : steps)
        apply(d, step);
    CHECK(paragraph(d, 10).text == u"c");
    CHECK(paragraph(d, 20).text == u"xde");

    CHECK(d.stories->find({2}) == before.stories->find({2}));
    CHECK(sameNode(body(d).at(1), body(before).at(1)));
    const Table& now = get<Table>(body(d), 0);
    const Table& old = get<Table>(body(before), 0);
    CHECK(now.rows[0] == old.rows[0]);
    CHECK(now.rows[1]->cells[0] == old.rows[1]->cells[0]);
    CHECK(now.rows[1]->cells[1] != old.rows[1]->cells[1]);
}

TEST_CASE("a step in a long story copies one chunk") {
    std::vector<Block> many;
    for (std::uint64_t id = 1; id <= 1000; ++id) {
        Paragraph each = p(u"text");
        each.id = {id};
        many.push_back(block(each));
    }
    Document d = withBody(doc(), BlockList(many));
    const Document before = d;
    apply(d, ReplaceText{{500}, 0, 1, {}});
    std::size_t changed = 0;
    REQUIRE(body(d).chunks().size() == body(before).chunks().size());
    for (std::size_t i = 0; i < body(d).chunks().size(); ++i)
        changed += body(d).chunks()[i] != body(before).chunks()[i] ? 1U : 0U;
    CHECK(changed == 1);
}
