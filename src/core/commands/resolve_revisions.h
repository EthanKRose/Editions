#pragma once

#include "core/commands/text.h"
#include "core/edit/editor.h"

#include <cstdint>
#include <optional>
#include <string>

namespace de {

enum class Resolution : std::uint8_t { Accept, Reject };

// What a tracked change does. Formatting: of text, paragraphs, tables, rows, cells and sections.
enum class RevisionKind : std::uint8_t { Insertion, Deletion, Formatting };

// Which tracked changes are meant: those for which all that is given holds. Without anything, all in all
// stories.
//
// A range means the text in it and the paragraph ends that it reaches over, both with their formatting, the
// formatting of paragraphs, tables, rows and cells that it touches, and the rows and cells of which it has
// all text, with the end of the last paragraph in them. The end of the last paragraph of a story belongs to
// a range that ends there.
struct RevisionFilter {
    std::optional<TextRange> range = {}; // in one story; its ends may come in any order
    std::optional<std::u16string> author = {};
    std::optional<RevisionKind> kind = {};
};

// Accepts or rejects tracked changes as one undo step (SPEC 6.5), which is itself never tracked. The
// selection stays where it is in the text. Nothing to resolve, or a range that is not in one story, gives no
// steps.
//
// Some changes belong together and go together, even if the filter means only one of them: both halves of a
// move (6.6), a paragraph end inserted by Enter and what that changed in the next paragraph, and the markers
// of a field (4.6). May throw std::bad_alloc.
Transaction resolveRevisions(const EditContext& context, const RevisionFilter& filter, Resolution resolution);

} // namespace de
