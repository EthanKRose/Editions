#include "core/model/validate.h"

#include "support/everything.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// The invariants that the document breaks, each once.
std::set<int> broken(const Document& document) {
    std::set<int> result;
    for (const Violation& violation : validate(document)) {
        CHECK_FALSE(violation.message.empty());
        result.insert(violation.invariant);
    }
    return result;
}

using Rules = std::set<int>;

template <class Object> Document withObject(Object object) { return doc(p({obj(std::move(object))})); }

Paragraph withSectionBreak(Paragraph paragraph) {
    paragraph.mark.sectionBreak = ref(SectionProps{});
    return paragraph;
}

Cell with(Cell target, std::uint32_t span, std::optional<VerticalMerge> merge = {}) {
    CellProps props = only(&CellProps::gridSpan, span);
    props.verticalMerge = merge;
    target.props = ref(props);
    return target;
}

Document withAnchors(Document document, const std::vector<AnchorRecord>& records) {
    document.anchors = ref(AnchorTable(records));
    return document;
}

AnchorRecord anchor(AnchorKind kind, Position start, Position end) {
    return {{{1}, kind, start, end}, ref(AnchorPayload{{}, ref(OpaqueXml{}), {}})};
}

OpaqueInline marker(MarkerRole role, std::uint64_t pair) { return {ref(OpaqueXml{}), role, {pair}}; }

} // namespace

TEST_CASE("a document that uses every node type is valid") {
    for (const Violation& violation : validate(everything()))
        FAIL_CHECK(violation.invariant << " in block " << violation.block.value << ": " << violation.message);
    CHECK(validate(doc(p())).empty());
}

TEST_CASE("rule 0: required pointers") {
    CHECK(broken(Document{}) == Rules{0}); // no body
    CHECK(broken(doc(p(), story(StoryKind::Body, p()))) == Rules{0});

    const auto without = [](auto member) {
        Document d = everything();
        d.*member = nullptr;
        return broken(d);
    };
    CHECK(without(&Document::stories).contains(0));
    CHECK(without(&Document::styles) == Rules{0});
    CHECK(without(&Document::numbering) == Rules{0, 6});
    CHECK(without(&Document::anchors) == Rules{0});
    CHECK(without(&Document::comments) == Rules{0, 6});
    CHECK(without(&Document::settings) == Rules{0});
    CHECK(without(&Document::finalSection) == Rules{0});

    CHECK(broken(doc(Block(Ref<Paragraph>()), p())) == Rules{0});
    CHECK(broken(doc(Block(Ref<Table>()))) == Rules{0});
    Paragraph paragraph = p(u"a");
    paragraph.props = nullptr;
    CHECK(broken(doc(paragraph)) == Rules{0});
    paragraph = p(u"a");
    paragraph.runs[0].props = nullptr;
    CHECK(broken(doc(paragraph)) == Rules{0});
    paragraph = p(u"a");
    paragraph.runs[0].marks =
        ref(RevisionMarks{ChangeMark{nullptr, {}}, {}, ref(PropsChange<RunProps>{nullptr, nullptr})});
    CHECK(broken(doc(paragraph)) == Rules{0});
    paragraph = p(u"\uFFFC");
    paragraph.objects = {Ref<Image>()};
    CHECK(broken(doc(paragraph)) == Rules{0});

    Table t = table(row(cell(p())));
    t.rows.push_back(nullptr);
    CHECK(broken(doc(t, p())) == Rules{0});
    Row r1 = row(cell(p()));
    r1.cells.push_back(nullptr);
    r1.shells = {nullptr};
    CHECK(broken(doc(table(r1), p())) == Rules{0});
    Wrapper w = wrapper(p());
    w.shell = nullptr;
    CHECK(broken(doc(w)) == Rules{0});
    FieldBlock f = contents(p());
    f.field = nullptr;
    CHECK(broken(doc(f)) == Rules{0});
    CHECK(broken(doc(OpaqueBlock{{}, nullptr}, p())) == Rules{0});

    Document d = doc(p());
    d.stories = ref(StoryMap({nullptr, d.stories->body()}));
    CHECK(broken(d) == Rules{0});
    StyleSheet sheet;
    sheet.styles = {nullptr};
    d = doc(p());
    d.styles = ref(sheet);
    CHECK(broken(d) == Rules{0});
}

TEST_CASE("rule 0: a tracked change of a table, row or cell has its old properties") {
    const auto withoutOld = [](auto node) {
        using Props = std::remove_cvref_t<decltype(*node.props)>;
        node.propsChange = ref(PropsChange<Props>{ref(RevisionInfo{u"Ann", "2026"}), nullptr});
        return node;
    };
    CHECK(broken(doc(withoutOld(table(row(cell(p())))), p())) == Rules{0});
    CHECK(broken(doc(table(withoutOld(row(cell(p())))), p())) == Rules{0});
    CHECK(broken(doc(table(row(withoutOld(cell(p())))), p())) == Rules{0});
}

TEST_CASE("rule 0: a style and its parts have all their properties") {
    const auto with = [](const Style& style) {
        StyleSheet sheet;
        sheet.styles = {ref(style)};
        Document d = doc(p());
        d.styles = ref(sheet);
        return broken(d);
    };
    REQUIRE(with({}).empty());
    const auto without = [&with](auto ofStyle, auto ofPart) {
        Style style;
        style.*ofStyle = nullptr;
        CHECK(with(style) == Rules{0});
        style = {};
        style.parts.emplace_back().*ofPart = nullptr;
        CHECK(with(style) == Rules{0});
    };
    without(&Style::paragraph, &TablePartStyle::paragraph);
    without(&Style::run, &TablePartStyle::run);
    without(&Style::table, &TablePartStyle::table);
    without(&Style::row, &TablePartStyle::row);
    without(&Style::cell, &TablePartStyle::cell);
}

TEST_CASE("rule 0: IDs of stories, comments, anchors and lists are unique") {
    Document d = doc(p(), story(StoryKind::Header, p()));
    d.stories = ref(
        StoryMap({d.stories->body(), d.stories->find({2}), ref(Story{{2}, StoryKind::Footer, blocks(p())})}));
    CHECK(broken(d).contains(0));

    d = everything();
    const Comment& comment = d.comments->all().front();
    d.comments = ref(CommentTable({comment, comment}));
    CHECK(broken(d) == Rules{0});

    d = everything();
    d.anchors = ref(AnchorTable({d.anchors->at(0), d.anchors->at(0)}));
    CHECK(broken(d) == Rules{0});

    d = everything();
    Numbering numbering = *d.numbering;
    numbering.instances.push_back(numbering.instances.front());
    d.numbering = ref(numbering);
    CHECK(broken(d) == Rules{0});
}

TEST_CASE("rule 0: style IDs are unique") {
    Style style;
    style.id = "Quote";
    StyleSheet sheet;
    sheet.styles = {ref(style)};
    Document d = doc(p());
    d.styles = ref(sheet);
    CHECK(broken(d).empty());
    sheet.styles.push_back(ref(style));
    d.styles = ref(sheet);
    CHECK(broken(d) == Rules{0});
}

TEST_CASE("rule 1: stories, cells and containers end with a paragraph") {
    CHECK(broken(doc()) == Rules{1});
    CHECK(broken(doc(p(), opaque())) == Rules{1});
    CHECK(broken(doc(p(), table(row(cell(p()))))) == Rules{1});
    CHECK(broken(doc(table(row(cell())), p())) == Rules{1});
    CHECK(broken(doc(table(row(cell(p(), table(row(cell(p())))))), p())) == Rules{1});
    CHECK(broken(doc(wrapper(), p())) == Rules{1});
    CHECK(broken(doc(contents(), p())) == Rules{1});
    CHECK(broken(doc(wrapper(wrapper(opaque())))) == Rules{1});
    CHECK(broken(doc(p(), story(StoryKind::Footnote))) == Rules{1});
    CHECK(broken(doc(wrapper(contents(p())))).empty());
}

TEST_CASE("rule 1: contents also start with a paragraph") {
    CHECK(broken(doc(contents(opaque(), p()))) == Rules{1});
    CHECK(broken(doc(contents(wrapper(opaque(), p()), p()))) == Rules{1});
    CHECK(broken(doc(contents(wrapper(p(), opaque(), p()), p()))).empty());
}

TEST_CASE("rule 2: no run ends inside a surrogate pair") {
    const auto split = [](std::uint32_t end) {
        Paragraph result = p({r(u"a\U0001F469b", bold())});
        Run first;
        first.end = end;
        result.runs.insert(result.runs.begin(), first);
        return result;
    };
    CHECK(broken(doc(split(1))).empty());
    CHECK(broken(doc(split(2))) == Rules{2});
    CHECK(broken(doc(split(3))).empty());

    Field field;
    const Paragraph inside = split(2);
    field.cached = {inside.text, inside.runs, {}};
    CHECK(broken(withObject(field)) == Rules{2});
}

TEST_CASE("rule 2: runs cover the text") {
    const auto withRuns = [](std::u16string text, const std::vector<std::uint32_t>& ends) {
        Paragraph paragraph;
        paragraph.text = std::move(text);
        for (const std::uint32_t end : ends) {
            Run run;
            run.end = end;
            run.props = ref(only(&RunProps::size, end)); // different neighbours
            paragraph.runs.push_back(run);
        }
        return broken(doc(paragraph));
    };
    CHECK(withRuns(u"abc", {1, 3}).empty());
    CHECK(withRuns(u"abc", {}) == Rules{2});
    CHECK(withRuns(u"abc", {2}) == Rules{2});
    CHECK(withRuns(u"abc", {4}) == Rules{2});
    CHECK(withRuns(u"abc", {std::numeric_limits<std::uint32_t>::max(), 3}) == Rules{2});
    CHECK(withRuns(u"abc", {0, 3}) == Rules{2});
    CHECK(withRuns(u"abc", {2, 2, 3}) == Rules{2});
    CHECK(withRuns(u"abc", {2, 1, 3}) == Rules{2});
    CHECK(withRuns(u"", {0}) == Rules{2});

    Paragraph unmerged = p(u"ab");
    unmerged.runs.insert(unmerged.runs.begin(), unmerged.runs.front());
    unmerged.runs.front().end = 1;
    CHECK(broken(doc(unmerged)) == Rules{2});
}

TEST_CASE("rule 2: objects match the object characters") {
    Paragraph paragraph = p({obj(Break{})});
    paragraph.objects.clear();
    CHECK(broken(doc(paragraph)) == Rules{2});
    paragraph.objects.assign(2, ref(Break{}));
    CHECK(broken(doc(paragraph)) == Rules{2});
    paragraph = p(u"a");
    paragraph.objects.emplace_back(ref(Break{}));
    CHECK(broken(doc(paragraph)) == Rules{2});
}

TEST_CASE("rule 2 holds in cached field results") {
    Field field;
    field.cached = slice({r(u"1")});
    CHECK(broken(withObject(field)).empty());
    field.cached.runs.clear();
    CHECK(broken(withObject(field)) == Rules{2});
    Field outer;
    outer.cached = slice({obj(field)});
    CHECK(broken(withObject(outer)) == Rules{2});
}

TEST_CASE("rule 2: text is legal wherever a user can see or search it") {
    CHECK(broken(doc(p(u"a\u000Bb"))) == Rules{2});
    CHECK(broken(doc(p(std::u16string{char16_t(0xD83D)}))) == Rules{2});
    CHECK(broken(doc(p(u"\uFFFE"))) == Rules{2});

    Image image;
    image.altText = u"\uFFFC";
    CHECK(broken(withObject(image)) == Rules{2});
    Field field;
    field.spec.instruction = u"\u0001";
    CHECK(broken(withObject(field)) == Rules{2});
    Paragraph paragraph = p(u"a");
    paragraph.mark.marks = ref(RevisionMarks{{}, ChangeMark{ref(RevisionInfo{u"\u0002", {}}), {}}, {}});
    CHECK(broken(doc(paragraph)) == Rules{2});
    OpaqueBlock unknown = opaque();
    unknown.xml = ref(OpaqueXml{{}, {}, {}, u"\u0003", {}});
    CHECK(broken(doc(unknown, p())) == Rules{2});
    CHECK(broken(withAnchors(doc(p()), {{{{1}, AnchorKind::Bookmark, {{1}, 0}, {{1}, 0}},
                                         ref(AnchorPayload{u"\u0004", {}, {}})}})) == Rules{2});
    Document d = everything();
    Comment comment = d.comments->all().front();
    comment.author = u"\u0005";
    d.comments = ref(CommentTable({comment}));
    CHECK(broken(d) == Rules{2});
}

TEST_CASE("rule 2: style and font names are legal text") {
    const std::u16string bad = u"\u0001";
    Style style;
    style.name = bad;
    StyleSheet sheet;
    sheet.styles = {ref(style)};
    Document d = doc(p());
    d.styles = ref(sheet);
    CHECK(broken(d) == Rules{2});

    for (const auto font : {&RunProps::fontAscii, &RunProps::fontHighAnsi, &RunProps::fontEastAsia,
                            &RunProps::fontComplex, &RunProps::symbolFont}) {
        const auto props = ref(only(font, bad));
        CHECK(broken(doc(p({r(u"a", *props)}))) == Rules{2});
        style = {};
        style.run = props;
        sheet.styles = {ref(style)};
        d.styles = ref(sheet);
        CHECK(broken(d) == Rules{2});
        Paragraph paragraph = p();
        paragraph.mark.props = props;
        CHECK(broken(doc(paragraph)) == Rules{2});
        paragraph.mark.props = ref(RunProps{});
        paragraph.mark.marks =
            ref(RevisionMarks{{}, {}, ref(PropsChange<RunProps>{ref(RevisionInfo{}), props})});
        CHECK(broken(doc(paragraph)) == Rules{2});
    }
}

TEST_CASE("rule 2: field markers come in complete, ordered groups within one story") {
    using enum MarkerRole;
    const auto inOneParagraph = [](const std::vector<OpaqueInline>& markers) {
        std::vector<Piece> pieces;
        pieces.reserve(markers.size());
        for (const OpaqueInline& each : markers)
            pieces.push_back(obj(each));
        return broken(doc(p(pieces)));
    };
    CHECK(inOneParagraph({marker(FieldBegin, 1), marker(FieldSeparate, 1), marker(FieldEnd, 1)}).empty());
    CHECK(inOneParagraph({marker(FieldBegin, 1), marker(FieldEnd, 1)}).empty());
    CHECK(inOneParagraph({marker(FieldBegin, 1)}) == Rules{2});
    CHECK(inOneParagraph({marker(FieldEnd, 1)}) == Rules{2});
    CHECK(inOneParagraph({marker(FieldBegin, 1), marker(FieldSeparate, 1)}) == Rules{2});
    CHECK(inOneParagraph({marker(FieldBegin, 1), marker(FieldCode, 1), marker(FieldCode, 1),
                          marker(FieldSeparate, 1), marker(FieldEnd, 1)})
              .empty());
    CHECK(inOneParagraph({marker(FieldCode, 1), marker(FieldEnd, 1)}) == Rules{2});
    CHECK(inOneParagraph({marker(FieldBegin, 1), marker(FieldSeparate, 1), marker(FieldCode, 1),
                          marker(FieldEnd, 1)}) == Rules{2});
    CHECK(inOneParagraph({marker(FieldEnd, 1), marker(FieldBegin, 1)}) == Rules{2});
    CHECK(inOneParagraph({marker(FieldBegin, 1), marker(FieldBegin, 1), marker(FieldEnd, 1)}) == Rules{2});
    CHECK(inOneParagraph({marker(FieldBegin, 1), marker(FieldEnd, 2)}) == Rules{2});
    CHECK(inOneParagraph({marker(FieldBegin, 0), marker(FieldEnd, 0)}) == Rules{2});
    CHECK(inOneParagraph({marker(None, 1)}) == Rules{2});

    CHECK(broken(doc(p({obj(marker(FieldBegin, 1))}), wrapper(p({obj(marker(FieldEnd, 1))})))).empty());
    CHECK(broken(doc(p({obj(marker(FieldBegin, 1))}),
                     story(StoryKind::Footnote, p({obj(marker(FieldEnd, 1))})))) == Rules{2});
}

TEST_CASE("rule 3: block IDs are unique across stories, rows and cells") {
    Paragraph paragraph = p();
    paragraph.id = {1};
    CHECK(broken(doc(paragraph, paragraph)) == Rules{3});
    CHECK(broken(doc(paragraph, story(StoryKind::Header, paragraph))) == Rules{3});
    Row r1 = row(cell(p()));
    r1.id = {1};
    CHECK(broken(doc(paragraph, table(r1), p())) == Rules{3});

    const Document d = doc(p());
    CHECK(broken(withBody(d, blocks(p()))) == Rules{3}); // no ID at all
}

TEST_CASE("rule 3: where a section may end") {
    const Paragraph end = withSectionBreak(p());
    CHECK(broken(doc(end, p())).empty());
    CHECK(broken(doc(wrapper(end, p()))).empty());
    CHECK(broken(doc(contents(p(), end), p())).empty());
    CHECK(broken(doc(contents(p(), wrapper(p(), end)), p())).empty());
    CHECK(broken(doc(wrapper(contents(p(), contents(end))))).empty());

    CHECK(broken(doc(table(row(cell(end))), p())) == Rules{3});
    CHECK(broken(doc(table(row(cell(wrapper(end)))), p())) == Rules{3});
    CHECK(broken(doc(p(), story(StoryKind::Header, end))) == Rules{3});
    CHECK(broken(doc(contents(end, p()))) == Rules{3});
    CHECK(broken(doc(contents(wrapper(end, p())))) == Rules{3});
    CHECK(broken(doc(contents(wrapper(end), p()))) == Rules{3});
    CHECK(broken(doc(contents(contents(end), p()))) == Rules{3});
}

TEST_CASE("rule 4: anchor positions exist and are in order") {
    using enum AnchorKind;
    // 1 "ab", 2 table, 3 row, 4 cell, 5 "c", 6 "d"; the footnote is 7
    const Document d = doc(p(u"ab"), table(row(cell(p(u"c")))), p(u"d"), story(StoryKind::Footnote, p(u"n")));
    const auto check = [&d](AnchorKind kind, Position start, Position end) {
        return broken(withAnchors(d, {anchor(kind, start, end)}));
    };
    CHECK(check(Bookmark, {{1}, 0}, {{1}, 2}).empty());
    CHECK(check(Bookmark, {{1}, 2}, {{1}, 2}).empty());
    CHECK(check(OpaqueRange, {{1}, 2}, {{5}, 0}).empty());
    CHECK(check(Bookmark, {{5}, 1}, {{6}, 0}).empty());

    CHECK(check(Bookmark, {{1}, 0}, {{1}, 3}) == Rules{4});
    CHECK(check(Bookmark, {{99}, 0}, {{1}, 1}) == Rules{4});
    CHECK(check(Bookmark, {{1}, 0}, {{2}, 0}) == Rules{4}); // a table has no text
    CHECK(check(Bookmark, {{1}, 2}, {{1}, 1}) == Rules{4});
    CHECK(check(Bookmark, {{6}, 0}, {{5}, 0}) == Rules{4});
    CHECK(check(Bookmark, {{1}, 0}, {{7}, 0}) == Rules{4}); // two stories
    CHECK(check(InlineWrapper, {{1}, 0}, {{5}, 0}) == Rules{4});
    CHECK(check(InlineWrapper, {{1}, 0}, {{1}, 1}).empty());

    AnchorRecord empty = anchor(Bookmark, {{1}, 0}, {{1}, 0});
    empty.payload = nullptr;
    CHECK(broken(withAnchors(d, {empty})) == Rules{0});
    empty = anchor(OpaqueRange, {{1}, 0}, {{1}, 0});
    empty.payload = ref(AnchorPayload{});
    CHECK(broken(withAnchors(d, {empty})) == Rules{0});
}

TEST_CASE("rule 4: no anchor lies inside a surrogate pair") {
    const Document before = doc(p(u"a\U0001F469b"), p(u"c"));
    const auto check = [&before](std::uint32_t start, std::uint32_t end) {
        const Document d = withAnchors(before, {anchor(AnchorKind::Bookmark, {{1}, start}, {{1}, end})});
        CHECK(validateTouched(before, d).size() == validate(d).size());
        return broken(d);
    };
    CHECK(check(1, 3).empty());
    CHECK(check(2, 3) == Rules{4});
    CHECK(check(1, 2) == Rules{4});

    // The text changes under an anchor that stays.
    const Document plain = withAnchors(doc(p(u"abcd")), {anchor(AnchorKind::Bookmark, {{1}, 2}, {{1}, 3})});
    const Document changed = withBody(plain, body(before));
    CHECK(broken(changed) == Rules{4});
    CHECK(validateTouched(plain, changed).size() == 1);
}

TEST_CASE("rule 4: inline wrappers are nested or apart") {
    using Range = std::pair<std::uint32_t, std::uint32_t>;
    const auto check = [](const std::vector<Range>& ranges, AnchorKind kind = AnchorKind::InlineWrapper) {
        std::vector<AnchorRecord> records;
        records.reserve(ranges.size());
        for (const auto& [start, end] : ranges) {
            records.push_back(anchor(kind, {{1}, start}, {{1}, end}));
            records.back().anchor.id = {records.size()};
        }
        return broken(withAnchors(doc(p(u"abcdefgh")), records));
    };
    CHECK(check({{0, 3}, {3, 5}}).empty()); // touching
    CHECK(check({{0, 3}, {0, 3}}).empty());
    CHECK(check({{1, 2}, {0, 3}, {0, 2}, {5, 8}, {3, 3}}).empty());
    CHECK(check({{0, 3}, {2, 5}}) == Rules{4});
    CHECK(check({{2, 5}, {0, 3}}) == Rules{4});
    CHECK(check({{0, 8}, {1, 3}, {2, 4}}) == Rules{4});
    CHECK(check({{0, 6}, {1, 2}, {5, 7}}) == Rules{4});
    CHECK(check({{0, 3}, {2, 5}}, AnchorKind::Bookmark).empty()); // bookmarks may cross
}

TEST_CASE("rule 5: rows fit the grid") {
    constexpr std::uint32_t huge = std::numeric_limits<std::uint32_t>::max();
    const auto check = [](Table t) { return broken(doc(std::move(t), p())); };
    CHECK(check(table(row(cell(p()), cell(p())), row(with(cell(p()), 2)))).empty());
    CHECK(check(table(row(cell(p())))).empty());
    CHECK(check(table(row(cell(p())), row(with(cell(p()), 2)))) == Rules{5});
    CHECK(check(table(row(cell(p())), row(with(cell(p()), huge), with(cell(p()), 2)))) == Rules{5});
    CHECK(check(table(row(with(cell(p()), 0)))) == Rules{5});

    Row shifted = row(cell(p()));
    shifted.props = ref(only(&RowProps::gridBefore, 1));
    CHECK(check(table(shifted)) == Rules{5});
    shifted.props = ref(only(&RowProps::gridAfter, huge));
    CHECK(check(table(shifted)) == Rules{5});
    CHECK(check(table(row(cell(p()), cell(p())),
                      Row{{}, ref(only(&RowProps::gridBefore, 1)), {ref(cell(p()))}, {}, {}, {}}))
              .empty());
}

TEST_CASE("rule 5: a merge continues a cell of the same place and span above") {
    using enum VerticalMerge;
    const auto check = [](Table t) { return broken(doc(std::move(t), p())); };
    const Row two = row(with(cell(p()), 1, Start), cell(p()));
    CHECK(check(table(two, row(with(cell(p()), 1, Continue), cell(p())))).empty());
    CHECK(check(table(two, row(with(cell(p()), 1, Continue), cell(p())), row(with(cell(p()), 1, Continue))))
              .empty());
    CHECK(check(table(row(with(cell(p()), 1, Continue)))) == Rules{5});
    CHECK(check(table(two, row(with(cell(p()), 2, Continue)))) == Rules{5});
    Row shifted = row(with(cell(p()), 1, Continue));
    shifted.props = ref(only(&RowProps::gridBefore, 2));
    CHECK(check(table(two, shifted)) == Rules{5});
}

TEST_CASE("rule 6: numbering, comment, note and story IDs that are used exist") {
    Paragraph item = p();
    item.props = ref(only(&ParagraphProps::numbering, NumId{3}));
    CHECK(broken(doc(item)) == Rules{6});
    item.props = ref(only(&ParagraphProps::numbering, NumId{0})); // no numbering
    CHECK(broken(doc(item)).empty());
    item.props = ref(only(&ParagraphProps::style, StyleId("Unknown")));
    CHECK(broken(doc(item)).empty());
    item.propsChange = // rejecting the change would bring it back
        ref(PropsChange<ParagraphProps>{ref(RevisionInfo{}),
                                        ref(only(&ParagraphProps::numbering, NumId{3}))});
    CHECK(broken(doc(item)) == Rules{6});

    CHECK(broken(withObject(NoteRef{{9}, false})) == Rules{6});
    CHECK(broken(withObject(NoteRef{{1}, false})) == Rules{6}); // the body is not a note

    Document d = doc(p());
    d.finalSection = ref(only(&SectionProps::footerEven, StoryId{9}));
    CHECK(broken(d) == Rules{6});
    d.finalSection = ref(only(&SectionProps::footerEven, StoryId{1}));
    CHECK(broken(d) == Rules{6});

    AnchorRecord range = anchor(AnchorKind::CommentRange, {{1}, 0}, {{1}, 0});
    range.payload = ref(AnchorPayload{{}, {}, {7}});
    CHECK(broken(withAnchors(doc(p()), {range})) == Rules{6});

    d = doc(p(), story(StoryKind::Comment, p()));
    Comment comment;
    comment.id = {1};
    comment.story = {2};
    d.comments = ref(CommentTable({comment}));
    CHECK(broken(d).empty());
    comment.parent = CommentId{5};
    d.comments = ref(CommentTable({comment}));
    CHECK(broken(d) == Rules{6});
    comment.parent = {};
    comment.story = {1};
    d.comments = ref(CommentTable({comment}));
    CHECK(broken(d) == Rules{6});

    d = doc(p());
    Numbering numbering;
    numbering.instances.push_back({{1}, {8}, {}});
    d.numbering = ref(numbering);
    CHECK(broken(d) == Rules{6});

    d = doc(p());
    Style style;
    style.paragraph = ref(only(&ParagraphProps::numbering, NumId{3}));
    d.styles = ref(StyleSheet{.styles = {ref(style)}, .unknown = {}});
    CHECK(broken(d) == Rules{6});
}

TEST_CASE("every violation is reported with its block") {
    Paragraph first = p(u"a");
    first.runs.clear();
    Paragraph second = p();
    second.props = ref(only(&ParagraphProps::numbering, NumId{3}));
    const std::vector<Violation> found = validate(doc(first, p(), second, first));
    REQUIRE(found.size() == 3);
    CHECK((found[0].invariant == 2 && found[0].block == BlockId{1}));
    CHECK((found[1].invariant == 6 && found[1].block == BlockId{3}));
    CHECK((found[2].invariant == 2 && found[2].block == BlockId{4}));
}
