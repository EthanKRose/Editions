#pragma once

#include <string_view>

namespace de {

// The Unicode character that a symbol font shows for one of its codes, U+F020 to U+F0FF: all of Symbol, and
// the bullets, arrows and other common signs of Wingdings. Any other character or font gives `c` back.
char16_t shownFor(std::u16string_view family, char16_t c);

} // namespace de
