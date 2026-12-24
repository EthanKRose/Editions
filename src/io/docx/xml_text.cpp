#include "io/docx/xml_text.h"

#include "io/base/unicode.h"

namespace de {

bool isXmlCharacter(char32_t character) {
    if (character < 0x20)
        return character == U'\t' || character == U'\n' || character == U'\r';
    return character < 0xD800 || (character >= 0xE000 && character < 0xFFFE) ||
           (character >= 0x10000 && character <= 0x10FFFF);
}

std::string legalXml(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t at = 0; at < text.size();) {
        const Utf8Character next = utf8At(text, at);
        appendUtf8(result, isXmlCharacter(next.value) ? next.value : 0xFFFD);
        at += next.length;
    }
    return result;
}

} // namespace de
