#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/style/list_level.h"
#include "core/style/style_index.h"

#include <cstdint>
#include <optional>

namespace de {

// List commands (SPEC 5.5). See text.h for what holds for all commands. They change the paragraphs that
// applyParagraphProps() would; the selection stays. A paragraph that enters a list or changes its level loses
// its direct start and first-line indents, which would hide those of the level.

// Puts the paragraphs into this list, those from another one at the level they have. NumId 0 takes them out
// of any list, also of one that their style names. Refuses a list that is not in the document.
Result<Transaction> setList(const EditContext& context, NumId list);

// A multilevel list shows the numbers of the levels above as well: 1.2.1.
enum class ListKind : std::uint8_t { Bulleted, Numbered, Multilevel };

// Makes the paragraphs a list of this kind. It is the list of the first of them, or else of the paragraph
// directly before, if that is of the same kind; otherwise a new one with nine default levels.
Transaction startList(const EditContext& context, ListKind kind);

// Moves the list items among the paragraphs this many levels deeper, or up if negative, within the nine there
// are.
Transaction changeListLevel(const EditContext& context, int by);

// Moves the list items among the paragraphs this many levels, and the start of the others by half an inch for
// each, within the widest page there is.
Transaction changeIndent(const EditContext& context, int by);

// Whether the selection starts where the text of a list item does. Field markers before it do not count.
bool startsListItem(const Document& document, const Selection& selection);

// Whether formatting the selection would change more than one list item.
bool touchesListItems(const Document& document, const Selection& selection);

// Of which kind the lists of a document are. Refers to it. One thread at a time.
class ListKinds {
public:
    explicit ListKinds(const Document& document)
        : styles_(*document.styles), levels_(*document.numbering, styles_) {}

    // Of a paragraph with these effective properties. Nothing if it is in no list.
    std::optional<ListKind> of(const ParagraphProps& props);

private:
    StyleIndex styles_;
    ListLevels levels_;
};

} // namespace de
