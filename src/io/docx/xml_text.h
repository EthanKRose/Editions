#pragma once

#include <string>
#include <string_view>

namespace de {

// Whether XML 1.0 allows the character at all, be it written as it is or as a reference.
bool isXmlCharacter(char32_t character);

// UTF-8 in which U+FFFD replaces whatever is no such character.
std::string legalXml(std::string_view text);

} // namespace de
