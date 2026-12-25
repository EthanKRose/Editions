#pragma once

#include "core/base/units.h"
#include "core/model/block_list.h"
#include "core/model/ids.h"
#include "core/model/inline.h"
#include "core/model/opaque.h"
#include "core/model/properties.h"
#include "core/model/revisions.h"

#include <cstdint>
#include <string>
#include <vector>

namespace de {

// The document tree (SPEC 4.2). Nodes are immutable once held by a Ref, so an unchanged pointer means
// unchanged content. Equality is deep and includes block IDs. It ignores which nodes and values are shared,
// except where sharing is content: whether neighbouring runs share a link, neighbouring rows or cells a
// content control, and an inserted paragraph mark its RevisionInfo with the next sibling's propsChange
// (SPEC 6.4). It does not compare that last one across other blocks, nor any other sharing of a RevisionInfo.
// Pointers are never null in a valid document unless the field says so.

// The paragraph's end, a real thing that can be tracked.
struct ParagraphMark {
    Ref<RunProps> props = emptyOf<RunProps>();
    Ref<RevisionMarks> marks;       // null: untracked
    Ref<SectionProps> sectionBreak; // set: this paragraph ends a section
};
bool operator==(const ParagraphMark&, const ParagraphMark&);

struct Paragraph {
    BlockId id;
    std::u16string text;
    std::vector<Run> runs;             // cover the text exactly; none for empty text
    std::vector<InlineObject> objects; // one per U+FFFC, in order
    Ref<ParagraphProps> props = emptyOf<ParagraphProps>();
    Ref<PropsChange<ParagraphProps>> propsChange; // null: no tracked change, here and below
    ParagraphMark mark;
};
bool operator==(const Paragraph&, const Paragraph&);

struct Cell {
    BlockId id;
    Ref<CellProps> props = emptyOf<CellProps>();
    BlockList children;
    Ref<RevisionMarks> marks; // null: untracked
    Ref<PropsChange<CellProps>> propsChange;
    std::vector<Ref<OpaqueXml>> shells; // content controls around it, outermost first
};
bool operator==(const Cell&, const Cell&);

// Neighbours that hold the same shell pointer are inside one content control.
struct Row {
    BlockId id;
    Ref<RowProps> props = emptyOf<RowProps>();
    std::vector<Ref<Cell>> cells;
    Ref<RevisionMarks> marks; // null: untracked
    Ref<PropsChange<RowProps>> propsChange;
    std::vector<Ref<OpaqueXml>> shells; // content controls around it, outermost first
};
bool operator==(const Row&, const Row&);

struct Table {
    BlockId id;
    Ref<TableProps> props = emptyOf<TableProps>();
    std::vector<Emu> grid; // column widths
    std::vector<Ref<Row>> rows;
    Ref<PropsChange<TableProps>> propsChange;
};
bool operator==(const Table&, const Table&);

// A table of contents.
struct FieldBlock {
    BlockId id;
    Ref<FieldSpec> field = emptyOf<FieldSpec>();
    BlockList children;
};
bool operator==(const FieldBlock&, const FieldBlock&);

// A content control around blocks. The shell is opaque, the children are ordinary.
struct Wrapper {
    BlockId id;
    Ref<OpaqueXml> shell = emptyOf<OpaqueXml>();
    BlockList children;
};
bool operator==(const Wrapper&, const Wrapper&);

struct OpaqueBlock {
    BlockId id;
    Ref<OpaqueXml> xml = emptyOf<OpaqueXml>();
};
bool operator==(const OpaqueBlock&, const OpaqueBlock&);

enum class StoryKind : std::uint8_t { Body, Header, Footer, Footnote, Comment };

// A flow of blocks of its own.
struct Story {
    StoryId id;
    StoryKind kind = StoryKind::Body;
    BlockList blocks;
    std::string docxId = {}; // note ID or part name in the file, empty for a new story
    // Of a footnote: the look of its number in front of its text. Null: that of a new note, which is in the
    // style for them.
    Ref<RunProps> numberLook = {};
    // Whether it has that number. Not where the reference has a mark of its own, which the text then repeats.
    bool hasNumber = true;
};
bool operator==(const Story&, const Story&);

} // namespace de
