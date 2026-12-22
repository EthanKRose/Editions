#include "core/model/document.h"

#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace de;
using namespace de::test;

namespace {

// Built from scratch on every call, so two results share no node.
Document sample() {
    Document d =
        doc(p({r(u"bold", bold()), r(u" and "), obj(Image{})}), table(row(cell(p(u"a")), cell(p(u"b")))),
            contents(p(u"entry")), wrapper(p(u"inside")), opaque(), p(u"end"));
    d.anchors = ref(
        AnchorTable({{{{1}, AnchorKind::Bookmark, {{1}, 0}, {{1}, 4}}, ref(AnchorPayload{u"x", {}, {}})}}));
    return d;
}

// The same document with every block ID changed, anchors included.
Document renumbered() {
    Document d = sample();
    Numberer numberer(100);
    std::vector<Block> blank;
    for (Block child : body(d)) {
        if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&child)) {
            Paragraph copy = **paragraph;
            copy.id = {};
            child = block(copy);
        }
        blank.push_back(child);
    }
    d = withBody(d, numberer.list(BlockList(blank)));
    d.anchors = ref(AnchorTable(
        {{{{1}, AnchorKind::Bookmark, {{100}, 0}, {{100}, 4}}, ref(AnchorPayload{u"x", {}, {}})}}));
    return d;
}

template <class T, class Change> bool changeIsSeen(const T& original, Change change) {
    T copy = original;
    if (!(copy == original))
        return false;
    change(copy);
    return !(copy == original);
}

} // namespace

TEST_CASE("documents built twice are equal although they share no node") {
    const Document a = sample();
    const Document b = sample();
    REQUIRE_FALSE(sameNode(body(a).front(), body(b).front()));
    CHECK(a == b);
    CHECK(body(a).front() == body(b).front());
    CHECK(equalIgnoringBlockIds(a, b));
}

TEST_CASE("equality sees a change at any depth") {
    const Document a = sample();
    const auto differs = [&a](const Document& b) { return !(a == b) && !equalIgnoringBlockIds(a, b); };

    Table t = get<Table>(body(a), 1);
    Row changedRow = *t.rows[0];
    Cell changedCell = *changedRow.cells[1];
    Paragraph changed = get<Paragraph>(changedCell.children, 0);
    changed.mark.marks = ref(RevisionMarks{{}, ChangeMark{ref(RevisionInfo{u"Ann", "2026"}), {}}, {}});
    changedCell.children = changedCell.children.replace(0, block(changed));
    changedRow.cells[1] = ref(changedCell);
    t.rows[0] = ref(changedRow);
    CHECK(differs(withBody(a, body(a).replace(1, block(t)))));

    CHECK(differs(withBody(a, body(a).erase(5))));
    CHECK(differs(withBody(a, body(a).replace(4, body(a).at(0)))));
    CHECK(differs(withStory(a, Story{{2}, StoryKind::Header, blocks(p())})));

    Document other = a;
    other.finalSection = ref(only(&SectionProps::pageWidth, 1));
    CHECK(differs(other));
    other = a;
    other.settings = ref(DocSettings{.evenAndOddHeaders = true, .footnotes = {}});
    CHECK(differs(other));
    other = a;
    other.comments = nullptr;
    CHECK(differs(other));
    CHECK_FALSE(other == a);
}

TEST_CASE("equality sees every field of the structs with pointers") {
    const auto xml = ref(OpaqueXml{"<a/>", {}, {}, {}, {}});
    const auto marks = ref(RevisionMarks{ChangeMark{}, {}, {}});

    CHECK(changeIsSeen(Run{}, [](Run& v) { v.end = 1; }));
    CHECK(changeIsSeen(Run{}, [](Run& v) { v.props = ref(bold()); }));
    CHECK(changeIsSeen(Run{}, [&](Run& v) { v.marks = marks; }));
    CHECK(changeIsSeen(Run{}, [](Run& v) { v.link = ref(Link{}); }));

    CHECK(changeIsSeen(ChangeMark{}, [](ChangeMark& v) { v.move = MoveId{1}; }));
    CHECK(changeIsSeen(ChangeMark{}, [](ChangeMark& v) { v.info = ref(RevisionInfo{u"B", {}}); }));
    CHECK(changeIsSeen(RevisionMarks{}, [](RevisionMarks& v) { v.inserted = ChangeMark{}; }));
    CHECK(changeIsSeen(RevisionMarks{}, [](RevisionMarks& v) { v.deleted = ChangeMark{}; }));
    CHECK(changeIsSeen(RevisionMarks{}, [](RevisionMarks& v) {
        v.formatted = ref(PropsChange<RunProps>{ref(RevisionInfo{}), ref(RunProps{})});
    }));

    const Paragraph paragraph = p(u"a");
    CHECK(changeIsSeen(paragraph, [](Paragraph& v) { v.id = {9}; }));
    CHECK(changeIsSeen(paragraph, [](Paragraph& v) { v.text = u"b"; }));
    CHECK(changeIsSeen(paragraph, [](Paragraph& v) { v.runs.clear(); }));
    CHECK(changeIsSeen(paragraph, [](Paragraph& v) { v.objects.emplace_back(ref(Break{})); }));
    CHECK(
        changeIsSeen(paragraph, [](Paragraph& v) { v.props = ref(only(&ParagraphProps::indentStart, 1)); }));
    CHECK(changeIsSeen(paragraph, [](Paragraph& v) {
        v.propsChange = ref(PropsChange<ParagraphProps>{ref(RevisionInfo{}), ref(ParagraphProps{})});
    }));
    CHECK(changeIsSeen(paragraph, [](Paragraph& v) { v.mark.props = ref(bold()); }));
    CHECK(changeIsSeen(paragraph, [](Paragraph& v) { v.mark.sectionBreak = ref(SectionProps{}); }));

    CHECK(changeIsSeen(Row{}, [&](Row& v) { v.shells.push_back(xml); }));
    CHECK(changeIsSeen(Row{}, [&](Row& v) { v.marks = marks; }));
    CHECK(changeIsSeen(Row{}, [](Row& v) { v.props = ref(only(&RowProps::gridBefore, 1)); }));
    CHECK(changeIsSeen(Cell{}, [&](Cell& v) { v.shells.push_back(xml); }));
    CHECK(changeIsSeen(Cell{}, [](Cell& v) { v.props = ref(only(&CellProps::gridSpan, 2)); }));
    CHECK(changeIsSeen(Table{}, [](Table& v) { v.grid.push_back(1); }));
    CHECK(changeIsSeen(Table{}, [](Table& v) { v.rows.push_back(ref(Row{})); }));
    CHECK(changeIsSeen(FieldBlock{},
                       [](FieldBlock& v) { v.field = ref(FieldSpec{.instruction = u"TOC", .target = {}}); }));
    CHECK(changeIsSeen(Wrapper{}, [&](Wrapper& v) { v.shell = xml; }));
    CHECK(changeIsSeen(OpaqueBlock{}, [&](OpaqueBlock& v) { v.xml = xml; }));

    CHECK(changeIsSeen(Image{}, [](Image& v) { v.layout = FloatLayout{}; }));
    CHECK(changeIsSeen(Image{}, [](Image& v) { v.altText = u"x"; }));
    CHECK(changeIsSeen(Image{}, [&](Image& v) { v.original = xml; }));
    CHECK(changeIsSeen(Field{}, [](Field& v) { v.cached = slice({r(u"1")}); }));
    CHECK(changeIsSeen(OpaqueInline{}, [](OpaqueInline& v) { v.role = MarkerRole::FieldEnd; }));
    CHECK(changeIsSeen(OpaqueInline{}, [](OpaqueInline& v) { v.pair = {1}; }));

    CHECK(changeIsSeen(SectionProps{}, [](SectionProps& v) { v.headerFirst = StoryId{1}; }));
    CHECK(changeIsSeen(SectionProps{}, [](SectionProps& v) { v.footnotes.start = 2; }));
    CHECK(changeIsSeen(SectionProps{}, [](SectionProps& v) {
        v.propsChange = ref(PropsChange<SectionProps>{ref(RevisionInfo{}), ref(SectionProps{})});
    }));

    CHECK(changeIsSeen(Style{}, [](Style& v) { v.run = ref(bold()); }));
    CHECK(changeIsSeen(Style{}, [](Style& v) { v.parts.emplace_back(); }));
    CHECK(changeIsSeen(StyleSheet{}, [](StyleSheet& v) { v.styles.push_back(ref(Style{})); }));
    CHECK(changeIsSeen(Numbering{}, [](Numbering& v) { v.abstracts.emplace_back(); }));
    CHECK(changeIsSeen(LevelOverride{}, [](LevelOverride& v) { v.definition = NumberingLevel{}; }));
    CHECK(changeIsSeen(AnchorRecord{}, [](AnchorRecord& v) { v.anchor.end.offset = 1; }));
    CHECK(
        changeIsSeen(AnchorRecord{}, [](AnchorRecord& v) { v.payload = ref(AnchorPayload{u"n", {}, {}}); }));
}

TEST_CASE("a paragraph and a table are different blocks") {
    CHECK_FALSE(block(Paragraph{}) == block(Table{}));
    CHECK_FALSE(InlineObject(ref(Break{})) == InlineObject(ref(NoteRef{})));
}

TEST_CASE("equal lists may be cut into different chunks") {
    std::vector<Block> all;
    all.reserve(200);
    for (int i = 0; i < 200; ++i)
        all.push_back(block(p(u"x")));
    const BlockList whole(all);
    const BlockList grown = BlockList(std::span(all).first(120)).insert(120, std::span(all).last(80));
    REQUIRE(whole.chunks()[0]->size() != grown.chunks()[0]->size());
    CHECK(whole == grown);
}

TEST_CASE("equality sees which neighbours share a link") {
    const auto linked = [](bool one) {
        const Link target{u"https://example.org", {}, {}};
        Piece a = r(u"a", bold());
        Piece b = r(u"b");
        a.run.link = ref(target);
        b.run.link = one ? a.run.link : ref(target);
        return p({a, b});
    };
    CHECK(linked(true) == linked(true));
    CHECK(linked(false) == linked(false));
    CHECK_FALSE(linked(true) == linked(false));
    CHECK(equalIgnoringBlockIds(doc(linked(false)), doc(linked(false))));
    CHECK_FALSE(equalIgnoringBlockIds(doc(linked(true)), doc(linked(false))));
}

TEST_CASE("equality sees which neighbouring rows and cells share a content control") {
    const auto shell = [] { return ref(OpaqueXml{"<w:sdt/>", {}, {}, {}, {}}); };
    const auto rows = [&shell](bool one) {
        Row a = row(cell(p()));
        Row b = a;
        a.shells = {shell()};
        b.shells = one ? a.shells : std::vector{shell()};
        return table(a, b);
    };
    const auto cells = [&shell](bool one) {
        Cell a = cell(p());
        Cell b = a;
        a.shells = {shell(), shell()};
        b.shells = {a.shells[0], one ? a.shells[1] : shell()};
        return table(row(a, b));
    };
    CHECK(rows(true) == rows(true));
    CHECK(rows(false) == rows(false));
    CHECK_FALSE(rows(true) == rows(false));
    CHECK(cells(true) == cells(true));
    CHECK_FALSE(cells(true) == cells(false));
    CHECK_FALSE(equalIgnoringBlockIds(doc(rows(true), p()), doc(rows(false), p())));
    CHECK_FALSE(equalIgnoringBlockIds(doc(cells(true), p()), doc(cells(false), p())));
}

TEST_CASE("equality sees whether a split and the new paragraph's formatting are one change") {
    const auto split = [](bool one) {
        Paragraph first = p(u"a");
        Paragraph second = p(u"b");
        const auto info = ref(RevisionInfo{u"Ann", "2026"});
        first.mark.marks = ref(RevisionMarks{ChangeMark{info, {}}, {}, {}});
        second.propsChange = ref(PropsChange<ParagraphProps>{one ? info : ref(*info), ref(ParagraphProps{})});
        return doc(first, second);
    };
    CHECK(split(true) == split(true));
    CHECK(split(false) == split(false));
    CHECK_FALSE(split(true) == split(false));
    CHECK_FALSE(equalIgnoringBlockIds(split(true), split(false)));
}

TEST_CASE("equality sees unknown content and file identities") {
    UnknownProps extra;
    extra.attributes.push_back({"w:x", "w:y", "1", "urn:w"});
    CHECK(changeIsSeen(Story{}, [](Story& v) { v.docxId = "5"; }));
    CHECK(changeIsSeen(NumberingInstance{}, [&](NumberingInstance& v) { v.unknown = extra; }));
    CHECK(changeIsSeen(LevelOverride{}, [&](LevelOverride& v) { v.unknown = extra; }));
    CHECK(changeIsSeen(Numbering{}, [&](Numbering& v) { v.unknown = extra; }));
    CHECK(changeIsSeen(Link{}, [&](Link& v) { v.unknown = extra; }));
    CHECK(changeIsSeen(Comment{}, [&](Comment& v) { v.unknown = extra; }));
    CHECK(changeIsSeen(RevisionInfo{}, [&](RevisionInfo& v) { v.unknown = extra; }));
    CHECK(changeIsSeen(FieldSpec{}, [&](FieldSpec& v) { v.unknown = extra; }));
    CHECK(changeIsSeen(AnchorPayload{}, [&](AnchorPayload& v) { v.unknown = extra; }));
    CHECK(changeIsSeen(DocSettings{}, [&](DocSettings& v) { v.unknown = extra; }));
}

TEST_CASE("comparison without block IDs maps them one to one, also in anchors") {
    const Document a = sample();
    const Document b = renumbered();
    REQUIRE(blockId(body(b).front()) == BlockId{100});
    CHECK_FALSE(a == b);
    CHECK(equalIgnoringBlockIds(a, b));

    Document moved = b;
    moved.anchors = ref(AnchorTable({{{{1}, AnchorKind::Bookmark, {blockId(body(b).back()), 0}, {{100}, 4}},
                                      ref(AnchorPayload{u"x", {}, {}})}}));
    CHECK_FALSE(equalIgnoringBlockIds(a, moved));
    CHECK_FALSE(equalIgnoringBlockIds(moved, a));

    // Shared nodes take part in the mapping as well: here only the anchor moved to another block.
    Document sameTree = a;
    const Position elsewhere{blockId(body(a).back()), 0};
    AnchorRecord record = a.anchors->at(0);
    record.anchor.start = record.anchor.end = elsewhere;
    sameTree.anchors = ref(AnchorTable({record}));
    Document collapsed = a;
    record.anchor.start = record.anchor.end = {{1}, 0};
    collapsed.anchors = ref(AnchorTable({record}));
    CHECK_FALSE(equalIgnoringBlockIds(collapsed, sameTree));
}
