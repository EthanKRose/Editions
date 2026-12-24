#pragma once

#include "core/base/result.h"
#include "core/commands/list.h"
#include "core/commands/props_patch.h"
#include "core/edit/editor.h"
#include "core/model/properties.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace de {

// Formatting commands (SPEC 5.5). See text.h for what holds for all commands. The selection stays.

// Changes the selected text, one step per paragraph, and by further steps the saved result of each field in
// it and the mark of each paragraph whose end is selected, or which is the empty last one of its story. All
// that changes in a table is one step for the outermost one. Links and tracked changes stay. At a caret in an
// empty paragraph it changes the mark; elsewhere it only sets how the next typed text looks
// (EditContext::typingProps). Field::props stays as it was in the file: a tracked change could not give it
// back.
Transaction applyRunProps(const EditContext& context, const RunPropsPatch& patch);

// Changes every paragraph that the selection touches, except a last one of which it only reaches the start.
// The empty last paragraph of a story counts as touched.
Transaction applyParagraphProps(const EditContext& context, const ParagraphPropsPatch& patch);

// Puts these tab stops among those of the same paragraphs, in the place of any at the same positions. One of
// the kind Clear takes the stop there away, also one of the style.
Transaction changeTabStops(const EditContext& context, const std::vector<TabStop>& changes);

// Aligns those paragraphs to a side of the page. Alignment::Start and End count from the direction of the
// paragraph, so in a selection of both directions some get the one and some the other.
enum class PageSide : std::uint8_t { Left, Right };
Transaction alignTo(const EditContext& context, PageSide side);

// Which formatting is switched on, for the UI to show. A plain value.
struct SelectionLook {
    bool bold = false, italic = false, underline = false; // all of the selected text, or what is typed next
    Alignment alignment = Alignment::Start;               // of the first selected paragraph
    bool isRightToLeft = false;                           // the same one
};
// Reads the selected paragraphs until nothing is switched on, so ask only when something has changed.
SelectionLook lookOf(const EditContext& context);

// What toolbars and dialogs show: the effective formatting of the selected text, or of what is typed next,
// and of the paragraphs that applyParagraphProps() would change. A value that is not the same everywhere is
// empty, as are those that StyleResolver leaves so. If only ends of paragraphs are selected, the text is the
// one that typing would put there. Reads all of the selection, so ask only when something has changed.
struct TextLook {
    RunProps text;
    ParagraphProps paragraph;
    bool isUnderlined = false;         // all of the text, in whatever way
    std::optional<ListKind> list = {}; // that all of the paragraphs are in, if it is the same
};
TextLook textLookOf(const EditContext& context);
// The same, but asks at each piece of text and each paragraph whether to go on, and gives nothing if not.
std::optional<TextLook> textLookOf(const EditContext& context, const std::function<bool()>& goesOn);

// Gives those paragraphs a paragraph style in the place of all their direct formatting, lists included; what
// Editions does not know about them is kept. A character style goes to the selected text as in
// applyRunProps(). Refuses any other style, and one that is not in the document.
Result<Transaction> applyStyle(const EditContext& context, const StyleId& style);

} // namespace de
