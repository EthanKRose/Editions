#pragma once

#include "core/edit/step.h"
#include "core/model/document.h"

#include <cstdint>
#include <string>
#include <vector>

namespace de {

// Text that is marked as deleted, in the offsets of the content it is in.
struct DeletedText {
    std::uint32_t from = 0, to = 0;
    std::uint32_t before = 0; // how much is deleted before it
};

// Content without its deleted runs, and what was taken out: in order, no two pieces touching.
struct LeftText {
    InlineSlice content;
    std::vector<DeletedText> deleted;
};

// Internal to src/core/commands: the content of a paragraph, or a saved field result, without its deleted
// runs, in one pass. Marks and records of the rest stay. For a document that can be edited, one ReplaceText
// from the first deleted piece to the last, and a SetAnchor for each anchor between, do the same.
LeftText withoutDeleted(const std::u16string& text, const std::vector<Run>& runs,
                        const std::vector<InlineObject>& objects);

// Where a place in the old content is in the new one. Inside deleted text: where that was.
std::uint32_t offsetWithout(const std::vector<DeletedText>& deleted, std::uint32_t offset);

// Internal to src/core/commands: accepts all tracked changes in the content of a slice, in all of its
// stories, as SPEC 6.5 says; anchors move with what is left. Nodes without a tracked change stay shared. The
// body may end with a table. A field of which this deletes a marker keeps the other ones.
void acceptChanges(Document& content);

} // namespace de
