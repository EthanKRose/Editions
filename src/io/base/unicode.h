#pragma once

#include <bit>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace de {

// Between UTF-8 of files and UTF-16 of the model. Nothing here fails: what is no Unicode becomes U+FFFD.
// The model takes less than Unicode, so its text still goes through legalText().

// The character that starts at a byte. If none does, `valid` is false and one byte is to be skipped.
struct Utf8Character {
    char32_t value = 0xFFFD;
    std::size_t length = 1;
    bool valid = false;
};
Utf8Character utf8At(std::string_view text, std::size_t at); // the caller ensures at < text.size()

bool isUtf8(std::string_view text);
void appendUtf8(std::string& text, char32_t character);
std::u16string toUtf16(std::string_view text);
std::string toUtf8(std::u16string_view text);
// The units as they are, unpaired surrogates included. An odd byte at the end is one bad unit.
std::u16string unitsOf(std::span<const std::byte> bytes, std::endian order);

} // namespace de
