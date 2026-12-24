#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/model/anchors.h"
#include "core/model/document.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Find and replace (SPEC 10). It reads the text that a person sees: hidden text, tracked deleted text and
// field markers are passed over, so a match can go across them, and a field shows its value. A match goes
// across formatting, but not across paragraphs, nor pictures, notes and breaks. It begins and ends between
// grapheme clusters. Cells that a vertical merge hides are left out. Time and memory are in proportion to the
// document.
//
// The order is that of reading: the body, its footnotes in the order of the references, and then section by
// section the headers and footers that are shown and were not before. Comments are not searched.

struct TextQuery {
    std::u16string text; // nothing finds nothing
    bool matchCase = false;
    bool wholeWords = false; // begins and ends where a word does, or a row of spaces or signs (wordAt())
};

// A range that a selection can hold, `from` before `to`, in one paragraph. Of a field it has all.
struct TextMatch {
    Position from, to;
    // Not if some of it is what a field or contents list shows, which the next update would write again.
    bool isReplaceable = true;

    friend bool operator==(const TextMatch&, const TextMatch&) = default;
};

// All matches that do not overlap, taken from the start of each paragraph. findText() and the replacements
// mean the same ones.
std::vector<TextMatch> findAll(const Document& document, const TextQuery& query);

// The same, but asks at each paragraph whether to go on, and gives nothing if not.
std::optional<std::vector<TextMatch>> findAll(const Document& document, const TextQuery& query,
                                              const std::function<bool()>& goesOn);

enum class FindDirection : std::uint8_t { Forward, Backward };
// The first match that begins at the place or behind it, or backwards the last one that ends at it or before.
// If there is none, it goes on from the other end. A place in a story that is not searched counts as the
// start.
std::optional<TextMatch> findText(const Document& document, const TextQuery& query, Position from,
                                  FindDirection direction);
// The same among the matches that findAll() has given for this document.
std::optional<TextMatch> findText(const Document& document, const std::vector<TextMatch>& all, Position from,
                                  FindDirection direction);

// Puts text in the place of all matches that can be replaced, as one undo step. It looks like the first
// character that it replaces and is in the same link if that has all of them. What was passed over stays,
// and so does an anchor that would be lost because all its text is replaced: it is around the new text then.
// A match that reads the same already is left alone. The caret stays where the head of the selection was.
// Refuses more new text than DocumentLimits allows.
Result<Transaction> replaceAll(const EditContext& context, const TextQuery& query, std::u16string_view text);
// The same for the selected match, with the caret behind the new text. Does nothing if the selection is not a
// match that can be replaced.
Result<Transaction> replaceMatch(const EditContext& context, const TextQuery& query,
                                 std::u16string_view text);

} // namespace de
