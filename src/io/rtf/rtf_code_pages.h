#pragma once

#include <cstdint>
#include <string_view>

namespace de {

// Internal to src/io/rtf: the code pages that RTF files say characters in.

// Of fonts with signs instead of letters. Their characters are those from U+F000 on, as in .docx files.
inline constexpr int symbolCodePage = 42;

// Of the \fcharset of a font. 0 if it is not known, or is that of the document.
int codePageOfCharset(int charset);

enum class CodePageKind : std::uint8_t { Known, TwoBytes, Unknown };
CodePageKind kindOf(int codePage);

// Of a code page of East Asia: whether a character that starts with the byte has a second one.
bool isFirstOfTwo(int codePage, unsigned char byte);

// U+FFFD if there is none, or if the code page is not of the kind Known.
char16_t characterOf(int codePage, unsigned char byte);

} // namespace de
