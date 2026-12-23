#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/model/ids.h"

#include <cstdint>

namespace de {

// List commands (SPEC 5.5). See text.h for what holds for all commands. They change the paragraphs that
// applyParagraphProps() would; the selection stays. A paragraph that enters a list or changes its level loses
// its direct start and first-line indents, which would hide those of the level.

// Puts the paragraphs into this list, those from another one at the level they have. NumId 0 takes them out
// of any list, also of one that their style names. Refuses a list that is not in the document.
Result<Transaction> setList(const EditContext& context, NumId list);

enum class ListKind : std::uint8_t { Bulleted, Numbered };

// Makes the paragraphs a list of this kind. It is the list of the first of them, or else of the paragraph
// directly before, if that is of the same kind; otherwise a new one with nine default levels.
Transaction startList(const EditContext& context, ListKind kind);

// Moves the list items among the paragraphs this many levels deeper, or up if negative, within the nine there
// are.
Transaction changeListLevel(const EditContext& context, int by);

} // namespace de
