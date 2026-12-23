#pragma once

#include "core/model/properties.h"
#include "layout/text_shaper.h"

#include <cstdint>
#include <optional>

namespace de {

// Which of the fonts of a run a character takes, as .docx divides them.
enum class FontSlot : std::uint8_t { Ascii, HighAnsi, EastAsia, Complex };

// The slot of a code point. Empty for the marks and joiners that all scripts share, which take the font of
// the text before them. Tabs, controls and objects are Ascii. A few graphemes still mix slots, such as a
// no-break space with a Thai vowel, U+0600 with a digit, or a Latin letter with U+3099: they are in two
// spans, and a shaper takes the first one for all of the grapheme.
std::optional<FontSlot> fontSlot(char32_t codePoint);

// What the shaper needs to know of a run for text of this slot; the range is left empty. `run` is resolved.
StyledSpan spanFor(const RunProps& run, FontSlot slot);

// How far text is raised, and lowered if negative, for a run whose span has this font size: superscript by a
// third and subscript by a sixth of the size of the run, which is half as large again.
Emu baselineShift(const RunProps& run, Emu size);

} // namespace de
