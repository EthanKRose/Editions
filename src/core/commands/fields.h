#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/model/ids.h"
#include "core/model/inline.h"

#include <string_view>

namespace de {

// Commands on fields (SPEC 4.6). See text.h for what holds for all commands.

// Puts a field in the place of the selection, as insertText() does with text: it looks like that, and is
// tracked as inserted text. `saved` is what it shows as long as nothing else is known. Refuses a contents
// list, which is a block, and a field without an instruction.
Result<Transaction> insertField(const EditContext& context, FieldSpec spec, std::u16string_view saved = {});

// "Update contents": gives the contents list with this ID one paragraph for each heading of the body, in the
// styles `toc 1` to `toc 9`, which are made if missing. An entry has the text of the heading and a tab with
// a PageRef to its hidden `_Toc` bookmark; that is made if missing. A page number that was known stays until
// layout knows better. A section break at the end of the list stays there. Without headings, one paragraph
// says so. Never tracked. If all is as it should be, there are no steps.
//
// The instruction stays as it is. Its switches:
//   \o "1-3"         the styles `heading 1` to `heading 9`, or some of them
//   \t "Name,1,..."  other styles, each with its level
//   \u               any outline level, but only those that \o allows
//   \h               the entries are links
//   \n "2-3"         no page numbers, or not at some levels
// Without the first three, \o and \u hold for all levels. Switches that only change the look are passed over.
// With one that asks for something else than headings (\a \b \c \f \l) the list is refused, as is a locked
// one.
Result<Transaction> updateContents(const EditContext& context, BlockId contents);

} // namespace de
