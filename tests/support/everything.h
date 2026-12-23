#pragma once

#include "support/build.h"

namespace de::test {

// A valid document that uses every node type and every kind of anchor and reference. The body blocks:
// 0 text, 1 all inline objects, 2 a list item, 3 a table with merges and a nested wrapper at the end of a
// cell, 4 contents that end a section, 5 a wrapper with a section break inside, 6 opaque, 7 empty paragraph.
// Stories: 2 footnote, 3 header, 4 comment, 5 reply.
inline Document everything() {
    const auto info = ref(RevisionInfo{u"Ann", "2026-12-21T10:00:00Z"});
    const auto xml = ref(OpaqueXml{"<w:sdt/>", {{"w", "urn:w"}}, {}, u"Control", {}});

    Piece inserted = r(u"tracked", bold());
    inserted.run.marks = ref(RevisionMarks{ChangeMark{info, {}}, ChangeMark{info, MoveId{1}},
                                           ref(PropsChange<RunProps>{info, ref(RunProps{})})});
    Piece linked = r(u"link");
    linked.run.link = ref(Link{u"https://example.org", {}, {}});
    const Paragraph text = p({r(u"tab\tline\n\U0001F469 "), inserted, linked});

    Image image;
    image.blob = Blob({std::byte{1}});
    image.altText = u"A picture";
    image.layout = FloatLayout{};
    Field pageNumber;
    pageNumber.spec = {FieldKind::Page, u"PAGE", {}, false};
    pageNumber.cached = slice({r(u"1"), obj(Break{BreakKind::Column})});
    const Paragraph objects =
        p({obj(image), obj(pageNumber), obj(NoteRef{{2}, false}), obj(Break{}),
           obj(OpaqueInline{xml, MarkerRole::None, {}}), obj(OpaqueInline{xml, MarkerRole::FieldBegin, {1}}),
           obj(OpaqueInline{xml, MarkerRole::FieldSeparate, {1}}), r(u"result"),
           obj(OpaqueInline{xml, MarkerRole::FieldEnd, {1}})});

    Paragraph item = p(u"item");
    ParagraphProps listed = only(&ParagraphProps::numbering, NumId{1});
    listed.style = "NoSuchStyle"; // allowed: resolves as the default style
    item.props = ref(listed);
    item.propsChange = ref(PropsChange<ParagraphProps>{info, ref(ParagraphProps{})});

    // Three grid columns: a wide merge over two rows, then a row that starts one column in.
    Cell wide = cell(p(u"wide"));
    CellProps start = only(&CellProps::gridSpan, 2);
    start.verticalMerge = VerticalMerge::Start;
    wide.props = ref(start);
    Cell below = cell(p());
    CellProps more = start;
    more.verticalMerge = VerticalMerge::Continue;
    below.props = ref(more);
    below.shells = {xml};
    Row last = row(cell(p()), cell(table(row(cell(p(u"nested")))), wrapper(p(u"inside a control"))));
    last.props = ref(only(&RowProps::gridBefore, 1));
    last.marks = ref(RevisionMarks{ChangeMark{info, {}}, {}, {}});
    Table merged = table(row(wide, cell(p(u"b"))), row(below, cell(p())), last);
    merged.grid.assign(3, fromPoints(100));

    Paragraph sectionEnd = p(u"last entry");
    SectionProps section = only(&SectionProps::headerDefault, StoryId{3});
    section.columnCount = 2;
    sectionEnd.mark.sectionBreak = ref(section);
    Paragraph wrappedEnd = p(u"wrapped");
    wrappedEnd.mark.sectionBreak = ref(SectionProps{});

    Document d =
        doc(text, objects, item, merged, contents(p(u"entry"), sectionEnd), wrapper(wrappedEnd, p(u"after")),
            opaque(), p(), story(StoryKind::Footnote, p(u"note")), story(StoryKind::Header, p(u"header")),
            story(StoryKind::Comment, p(u"comment")), story(StoryKind::Comment, p(u"reply")));

    NumberingLevel level;
    level.text = u"%1.";
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    d.numbering = ref(numbering);

    Comment root;
    root.id = {1};
    root.author = u"Ann";
    root.story = {4};
    Comment reply = root;
    reply.id = {2};
    reply.parent = root.id;
    reply.story = {5};
    d.comments = ref(CommentTable({root, reply}));

    const BlockId first = blockId(body(d).at(0));
    const BlockId second = blockId(body(d).at(1));
    d.anchors = ref(AnchorTable({
        {{{1}, AnchorKind::Bookmark, {first, 2}, {second, 1}}, ref(AnchorPayload{u"mark", {}, {}})},
        {{{2}, AnchorKind::CommentRange, {first, 0}, {first, 3}}, ref(AnchorPayload{{}, {}, {1}})},
        {{{3}, AnchorKind::InlineWrapper, {first, 1}, {first, 3}}, ref(AnchorPayload{{}, xml, {}})},
        {{{4}, AnchorKind::OpaqueRange, {second, 0}, {second, 0}}, ref(AnchorPayload{{}, xml, {}})},
    }));
    return d;
}

} // namespace de::test
