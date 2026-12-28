#pragma once

#include "core/model/document.h"

#include <string>
#include <vector>

namespace de {

// One broken rule of SPEC 4.3.
struct Violation {
    // 1 to 6 as numbered there. 0 is what those rules take for granted: a required pointer is null, there is
    // not exactly one body, or two stories, comments, anchors, styles or list definitions share an ID.
    int invariant = 0;
    BlockId block; // where; none for document parts and stories, which the message names
    std::string message;
};

// Every violation in the document; empty if it is valid. Rule 2 includes legal text (SPEC 4.1) and complete
// groups of field markers (4.6), rule 4 that an InlineWrapper lies in one paragraph (6.1). Safe on any
// document made of these types, however broken. It recurses over nested blocks, fields in cached field
// results and old section properties, whose depth importers and commands cap (SPEC 5.5, 8.6).
std::vector<Violation> validate(const Document& document);

// The same rules for what differs between a valid `before` and `after`: nodes with a new pointer, the tables
// that contain them, changed document parts, and anchors that changed or that point into changed or removed
// blocks. Shared nodes are skipped by pointer. The structure of the document (IDs, not contents) is walked
// only if a block is new or such an anchor exists, all contents only if the field markers in a paragraph
// change, a paragraph with field markers comes, goes or moves to another parent, or a note is removed.
//
// It cannot find what breaks in a paragraph that did not change itself: a number or header it refers to was
// removed or changed its kind. Nor does it see that moving blocks among their siblings reversed the ends
// of an anchor in blocks that did not change, or the order of field markers in blocks whose markers did not
// change. If `before` is invalid, it may report nothing about that.
std::vector<Violation> validateTouched(const Document& before, const Document& after);

} // namespace de
