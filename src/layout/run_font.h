#pragma once

#include "core/model/properties.h"
#include "layout/text_shaper.h"

#include <cstdint>
#include <optional>

namespace de {

// Which of the fonts of a run a character takes, as .docx divides them.
enum class FontSlot : std::uint8_t { Ascii, HighAnsi, EastAsia, Complex };

// The slot of a code point. Empty for marks, joiners and other characters that take the font of the text
// before them, so that no grapheme is cut in two. Tabs, controls and objects are Ascii.
std::optional<FontSlot> fontSlot(char32_t codePoint);

// What the shaper needs to know of a run for text of this slot; the range is left empty. `run` is resolved.
StyledSpan spanFor(const RunProps& run, FontSlot slot);

} // namespace de
