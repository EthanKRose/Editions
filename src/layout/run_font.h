#pragma once

#include "core/model/properties.h"
#include "layout/text_shaper.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Which of the fonts of a run a character takes, as .docx divides them.
enum class FontSlot : std::uint8_t { Ascii, HighAnsi, EastAsia, Complex };

// The slot of a code point. Empty for the marks and joiners that all scripts share, which take the font of
// the text before them. Tabs, controls and objects are Ascii. A few graphemes still mix slots, such as a
// no-break space with a Thai vowel, U+0600 with a digit, or a Latin letter with U+3099: they are in two
// spans, and a shaper takes the first one for all of the grapheme.
std::optional<FontSlot> fontSlot(char32_t codePoint);

// What the shaper needs to know of a run for text of this slot; the range is left empty. `run` is resolved.
// `isSmall`: for small capitals, which have four fifths of the size, as in LibreOffice (SMALL_CAPS_PERCENTAGE
// in include/editeng/svxfont.hxx).
StyledSpan spanFor(const RunProps& run, FontSlot slot, bool isSmall = false);

// The size that the font of a span has without small capitals: lines and shifts go by it, so that they are
// the same for all of a word.
Emu fullSize(Emu size, bool isSmall);

// The label of a list item as its look shows it: in upper case if that asks for capitals, with small ones as
// spans of their own. All of it takes the font for its first character.
struct LabelText {
    std::u16string text;
    std::vector<StyledSpan> spans; // none if there is no text
    FontRequest font;              // in the full size
};
LabelText labelText(std::u16string_view text, const RunProps& look);

// How far text is raised, and lowered if negative, for a run whose span has this full font size: superscript
// by a third and subscript by a sixth of the size of the run, which is half as large again.
Emu baselineShift(const RunProps& run, Emu size);

} // namespace de
