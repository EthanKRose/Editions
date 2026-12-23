#pragma once

#include "core/edit/editor.h"
#include "core/model/anchors.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace de {

// Typing, deleting and Enter (SPEC 5.5). Each command reads the context and returns a transaction for
// Editor::run(); it changes nothing itself. The ends of the selection count from the start of their
// grapheme cluster. A command with nothing to do returns no steps, but it may still move the caret.
//
// With tracking on, all commands here and in format.h and list.h follow the table in SPEC 6.4: what was there
// stays and is marked, but what this author inserted goes for real. The rest of these comments says what they
// do without it. All may throw std::bad_alloc.

// What an input method asks to replace. The ends may come in any order, and lie inside a grapheme cluster:
// only one inside a surrogate pair moves to the start of that.
struct TextRange {
    Position from, to;
};

// Puts text in the place of `replace` if given, otherwise of the selection. CR and CRLF become line breaks,
// and characters that no document may hold become U+FFFD. The text looks as chosen at the
// caret, or else like the first character it replaces that is in no link and no note reference, or else as
// SPEC 5.5 says for new text. It counts as typing. Tracked, it comes behind the old text.
Transaction insertText(const EditContext& context, std::u16string_view text,
                       std::optional<TextRange> replace = {});
// The same for an input method, for which the selection goes first: `replace` takes it along, or it goes as
// well. Both are places in the document as it is.
Transaction insertComposed(const EditContext& context, std::u16string_view text,
                           std::optional<TextRange> replace);

// What goes when nothing is selected.
enum class DeleteUnit : std::uint8_t {
    GraphemeBefore, // Backspace
    GraphemeAfter,  // Delete
    WordBefore,     // the word before the caret and the spaces between them
    WordAfter       // the spaces after the caret and the word behind them
};

// Deletes the selection, or one unit at the caret. A selection from the first to the last position of a
// story, over more than one paragraph, leaves one empty paragraph of it, with the properties and the mark of
// the last one.
//
// One unit never takes field markers along: they are stepped over, and if only they are before the edge of
// the paragraph, the caret counts as being there. At the start, deleting backwards first takes the paragraph
// out of its list, and then joins it to the paragraph before; at the end, deleting forwards joins the next
// one. If the neighbour is no paragraph under the same parent, the caret only moves:
// - backwards to the end of the paragraph before, in reading order: for a table directly before, into its
//   last cell;
// - forwards to the start of the next one: for a table directly after, into its first cell.
// If that neighbour is a table or container and the paragraph is empty, the paragraph goes, unless the edge
// rules of SPEC 6.5 keep it or it separates two tables. So one key never removes a table, a container or an
// opaque block; selecting it does.
//
// Tracked, the caret ends before the marked text after deleting backwards and behind it after deleting
// forwards, also if that was marked already, so that the next key goes on.
Transaction deleteSelection(const EditContext& context, DeleteUnit unit);

// Enter: replaces the selection by a paragraph end. In an empty list item it goes up one level instead,
// or ends the list at the top one. Inside an inline content control it is a line break. The formatting for
// typing goes on in the new paragraph, unless that is in another style. Tracked, a paragraph with nothing but
// deleted text counts as empty, and such text behind the caret does not count.
Transaction splitParagraph(const EditContext& context);

} // namespace de
