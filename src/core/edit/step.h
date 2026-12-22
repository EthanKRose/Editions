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

// SPEC 5.2 lists four more, which come with their implementation.
using Step = std::variant<ReplaceText, SetRuns, ReplaceObject, SplitParagraph, JoinParagraphs>;

// What a step did to one anchor. Empty: the anchor did not exist.
struct AnchorPatch {
    AnchorId id;
    std::optional<AnchorRecord> before, after;
};

// A step that was applied, with what it takes to undo it. Shares the old content.
struct Applied {
    Step step;
    Step inverse;    // applied to the result, gives a document deeply equal to the original
    Mapping mapping; // from the original to the result
    std::vector<AnchorPatch> anchors = {}; // always empty for now, see applyStep
};

// Whether a paragraph can hold this many units together: its offsets have 32 bits.
constexpr bool fitsParagraph(std::size_t length, std::size_t added) {
    constexpr std::size_t most = std::numeric_limits<std::uint32_t>::max();
    return length <= most && added <= most - length;
}

// Applies the step to `working`, the caller's private copy of the root of a valid document. All nodes it does
// not touch stay shared. On an error, or if memory runs out, `working` is unchanged. It checks what the step
// itself needs; whether the values in it are valid in this document (such as a section break in a cell, or
// the author of a tracked change) is for validateTouched().
//
// Anchors are NOT moved yet: after a step that changes text or paragraphs, anchors in them may be wrong.
Result<Applied> applyStep(Document& working, const Step& step);

} // namespace de
