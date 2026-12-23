#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace de {

// A copy of text that the document may hold (SPEC 4.1): U+FFFD replaces, one for one, unpaired surrogates,
// U+FFFC, U+FFFE, U+FFFF and C0 controls other than tab and newline. The length never changes.
std::u16string legalText(std::u16string_view text);

// Whether the offset lies between the two units of a surrogate pair. Any offset is allowed.
bool insideSurrogatePair(std::u16string_view text, std::size_t offset);

} // namespace de
