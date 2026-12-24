#pragma once

#include "core/base/result.h"
#include "core/edit/mapping.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <variant>
#include <vector>

namespace de {

// The primitive, exactly reversible edits that everything else is made of (SPEC 5.2). A step is a plain value
// that shares the content it holds. It contains no policy: the command that builds it decides.
// Offsets are UTF-16 units; none may lie inside a surrogate pair. The ends of runs in a step count from the
// start of its slice or range. Neighbouring runs need not differ: applying a step merges equal ones.

// Replaces [from, to) of one paragraph. Characters that no document may hold become U+FFFD, as in
// legalText(); U+FFFC stands for the slice's objects, one each.
struct ReplaceText {
    BlockId block;
    std::uint32_t from = 0, to = 0;
    InlineSlice slice = {};
};

// Gives [from, to) of one paragraph new formatting, tracking marks and links.
struct SetRuns {
    BlockId block;
    std::uint32_t from = 0, to = 0;
    std::vector<Run> runs = {};
};

// Puts another inline object in the place of the one at the offset.
struct ReplaceObject {
    BlockId block;
    std::uint32_t offset = 0;
    InlineObject object = {};
};

// All of a paragraph except its ID and content.
struct ParagraphAttrs {
    Ref<ParagraphProps> props = emptyOf<ParagraphProps>(); // never null
    Ref<PropsChange<ParagraphProps>> propsChange = {};     // null: no tracked change
    ParagraphMark mark = {};
};

// Moves the content from the offset on into a new paragraph right after this one, which keeps its ID.
struct SplitParagraph {
    BlockId block;
    std::uint32_t offset = 0;
    ParagraphAttrs firstHalf = {}, secondHalf = {};
    BlockId newId = {}; // not used anywhere in the document
    // Set by inverses: the nodes there were before. Each is put back itself if it equals the result and
    // shares its pointers, so that whatever is remembered about it stays valid. They never change what the
    // step means.
    Ref<Paragraph> oldFirst = {}, oldSecond = {};
};

// Appends the content of `second` to `first`, which keeps its ID. `second` must be the next block after
// `first` in the same story, cell or container.
struct JoinParagraphs {
    BlockId first, second;
    ParagraphAttrs result = {};
    Ref<Paragraph> old = {}; // as in SplitParagraph
};

// The same for the other nodes: all but the ID and the children. An opaque block has no attributes.
struct TableAttrs {
    Ref<TableProps> props = emptyOf<TableProps>(); // never null
    Ref<PropsChange<TableProps>> propsChange = {};
    std::vector<Emu> grid = {};
};
struct RowAttrs {
    Ref<RowProps> props = emptyOf<RowProps>(); // never null
    Ref<RevisionMarks> marks = {};
    Ref<PropsChange<RowProps>> propsChange = {};
    std::vector<Ref<OpaqueXml>> shells = {}; // none null
};
struct CellAttrs {
    Ref<CellProps> props = emptyOf<CellProps>(); // never null
    Ref<RevisionMarks> marks = {};
    Ref<PropsChange<CellProps>> propsChange = {};
    std::vector<Ref<OpaqueXml>> shells = {}; // none null
};
struct WrapperAttrs {
    Ref<OpaqueXml> shell = emptyOf<OpaqueXml>(); // never null
};
struct FieldBlockAttrs {
    Ref<FieldSpec> field = emptyOf<FieldSpec>(); // never null
};
using BlockAttrs =
    std::variant<ParagraphAttrs, TableAttrs, RowAttrs, CellAttrs, WrapperAttrs, FieldBlockAttrs>;

// Gives a paragraph, table, row, cell or container new attributes, which must be those of its kind.
struct SetBlockAttrs {
    BlockId block;
    BlockAttrs attrs = {};
};

using ParentId = std::variant<StoryId, BlockId>; // a story has no block ID
using Children = std::variant<std::vector<Block>, std::vector<Ref<Row>>, std::vector<Ref<Cell>>>;

// Puts `newChildren` in the place of `count` children from `index` on. The parent is a story, cell, Wrapper
// or FieldBlock with blocks, a table with rows or a row with cells; an empty list fits all of them.
//
// The new nodes are taken as they are. None is null, and each ID, nested ones included, is set and used
// nowhere else in the document. The ID of a removed node may return: positions in a paragraph that is there
// before and after keep their offset, up to the new length. All others in removed blocks go to `fallback`.
struct ReplaceChildren {
    ParentId parent;
    std::size_t index = 0, count = 0;
    Children newChildren = {};
    // Where positions in all removed blocks go: a place in the same story after the step. Empty: for each
    // removed paragraph the end of the nearest one before it, in the old order, that is still there, or else
    // the start of the nearest one after it. Those in the same cell, Wrapper or FieldBlock come first, then
    // those in the one around that, and so on. So positions keep their order if the remaining paragraphs do.
    // If none remains, the start of the story's first paragraph; if there is none, Position{}.
    std::optional<Position> fallback = {};
};

// Adds the story, or replaces the one with its ID. Only the body's ID can be, and must be, a body.
struct SetStory {
    Ref<Story> story; // under the same conditions as new children
};
// The body cannot be removed. Nor does this look for references to the story.
struct RemoveStory {
    StoryId id;
};

// Adds the anchor, gives it another range or payload, or removes it if there is no record. The ends must
// exist in one story, in order and not inside a surrogate pair; those of an InlineWrapper in one paragraph.
struct SetAnchor {
    AnchorId id; // set, and the same as the record's
    std::optional<AnchorRecord> record = {};
};

// Replaces one part of the document. Of stories, positions behave as in ReplaceChildren without a fallback;
// in a removed one they map to Position{}. Of anchors, each that changes has to be as SetAnchor says.
struct SetPart {
    std::variant<Ref<StyleSheet>, Ref<Numbering>, Ref<DocSettings>, Ref<SectionProps>, // the final section
                 Ref<CommentTable>, Ref<AnchorTable>, SetStory, RemoveStory>
        value; // never null
};

using Step = std::variant<ReplaceText, SetRuns, ReplaceObject, SplitParagraph, JoinParagraphs, SetBlockAttrs,
                          ReplaceChildren, SetAnchor, SetPart>;

// What a step did to one anchor. Empty: the anchor did not exist.
struct AnchorPatch {
    AnchorId id;
    std::optional<AnchorRecord> before, after;
};

// A step that was applied, with what undoStep() and redoStep() need. Shares the old content. Positions
// outside the document follow undo and redo through `mapping`, inverted for undo, never through the mapping
// of the applied inverse: that one does not know a fallback that the step named.
struct Applied {
    Step step;
    Step inverse;    // applied to the result by undoStep(), gives a document deeply equal to the original
    Mapping mapping; // from the original to the result
    std::vector<AnchorPatch> anchors = {}; // of every anchor that changed, sorted by ID
};

// Whether a paragraph can hold this many units together: its offsets have 32 bits.
constexpr bool fitsParagraph(std::size_t length, std::size_t added) {
    constexpr std::size_t most = std::numeric_limits<std::uint32_t>::max();
    return length <= most && added <= most - length;
}

// Applies the step to `working`, the caller's private copy of the root of a valid document. All nodes it does
// not touch stay shared. On an error, or if memory runs out, `working` is unchanged.
//
// A step checks what it and later steps need, so that each step that works can also be undone: that blocks,
// ranges and offsets exist and are of the right kind, that no node or main property is null, and of the rules
// in SPEC 4.3
// - 1: that no story, cell, Wrapper or FieldBlock is left empty, but not that a paragraph ends it,
// - 2: that runs and objects fit the text of a paragraph and the text is legal, but not that equal runs of a
//      new node are merged, nor anything inside objects, marks and links,
// - 3: that block IDs are set and unique, but not where section breaks are.
// The rest is for validateTouched() after the last step: also content controls that cross because a SetAnchor
// put them there (4), table grids (5), which may be irregular between two steps, and references to numbering,
// comments and stories (6).
//
// Anchors with an end in what the step changes move or go with it, as SPEC 6.1 says for each kind. A split
// strictly inside an InlineWrapper fails.
Result<Applied> applyStep(Document& working, const Step& step);

// Undo and redo of a step: `working` is a private copy of the very document that applying it produced or
// started from. They change the tree and then put back each recorded anchor. applyStep(inverse) is not the
// same: it would map the anchors, which cannot restore them (SPEC 5.4). On an error, or if memory runs out,
// `working` is unchanged.
Result<void> undoStep(Document& working, const Applied& applied);
Result<void> redoStep(Document& working, const Applied& applied);

} // namespace de
