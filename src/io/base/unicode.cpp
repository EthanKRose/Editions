#include "io/base/unicode.h"

namespace de {

Utf8Character utf8At(std::string_view text, std::size_t at) {
    const auto byteAt = [&](std::size_t i) -> char32_t {
        return i < text.size() ? static_cast<unsigned char>(text[i]) : 0U;
    };
    const char32_t lead = byteAt(at);
    if (lead < 0x80)
        return {lead, 1, true};
    const std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
    if (lead < 0xC2 || lead > 0xF4)
        return {};
    char32_t value = lead & (0xFFU >> (length + 1));
    for (std::size_t i = 1; i < length; ++i) {
        const char32_t next = byteAt(at + i);
        if ((next & 0xC0U) != 0x80)
            return {};
        value = value << 6U | (next & 0x3FU);
    }
    const bool isOverlong = (length == 3 && value < 0x800) || (length == 4 && value < 0x10000);
    if (isOverlong || (value >= 0xD800 && value <= 0xDFFF) || value > 0x10FFFF)
        return {};
    return {value, length, true};
}

bool isUtf8(std::string_view text) {
    for (std::size_t at = 0; at < text.size();) {
        const Utf8Character next = utf8At(text, at);
        if (!next.valid)
            return false;
        at += next.length;
    }
    return true;
}

void appendUtf8(std::string& text, char32_t character) {
    const auto add = [&](char32_t byte) { text += static_cast<char>(static_cast<unsigned char>(byte)); };
    if (character < 0x80) {
        add(character);
    } else if (character < 0x800) {
        add(0xC0U | character >> 6U);
        add(0x80U | (character & 0x3FU));
    } else if (character < 0x10000) {
        add(0xE0U | character >> 12U);
        add(0x80U | (character >> 6U & 0x3FU));
        add(0x80U | (character & 0x3FU));
    } else {
        add(0xF0U | character >> 18U);
        add(0x80U | (character >> 12U & 0x3FU));
        add(0x80U | (character >> 6U & 0x3FU));
        add(0x80U | (character & 0x3FU));
    }
}

std::u16string toUtf16(std::string_view text) {
    std::u16string result;
    result.reserve(text.size());
    for (std::size_t at = 0; at < text.size();) {
        const Utf8Character next = utf8At(text, at);
        if (next.value < 0x10000) {
            result += static_cast<char16_t>(next.value);
        } else {
            result += static_cast<char16_t>(0xD800U + ((next.value - 0x10000) >> 10U));
            result += static_cast<char16_t>(0xDC00U + ((next.value - 0x10000) & 0x3FFU));
        }
        at += next.length;
    }
    return result;
}

std::string toUtf8(std::u16string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char32_t unit = text[i];
        const bool isHigh = unit >= 0xD800 && unit <= 0xDBFF;
        if (isHigh && i + 1 < text.size() && text[i + 1] >= 0xDC00 && text[i + 1] <= 0xDFFF)
            appendUtf8(result, 0x10000 + ((unit - 0xD800) << 10U) + (char32_t{text[++i]} - 0xDC00));
        else
            appendUtf8(result, unit >= 0xD800 && unit <= 0xDFFF ? 0xFFFD : unit);
    }
    return result;
}

std::u16string unitsOf(std::span<const std::byte> bytes, std::endian order) {
    std::u16string result;
    result.reserve(bytes.size() / 2 + 1);
    const std::size_t low = order == std::endian::little ? 0 : 1;
    for (std::size_t i = 0; i + 1 < bytes.size(); i += 2)
        result += static_cast<char16_t>(std::to_integer<unsigned>(bytes[i + low]) |
                                        std::to_integer<unsigned>(bytes[i + 1 - low]) << 8U);
    if (bytes.size() % 2 != 0)
        result += u'\uFFFD';
    return result;
}

} // namespace de
