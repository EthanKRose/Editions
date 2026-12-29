#pragma once

#include "core/model/properties.h"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace de {

// Internal to the RTF writer. Text as ASCII. `isAll`: what is ASCII already too, as in a font of signs a byte
// is another character.
std::string rtfText(std::u16string_view text, bool isAll = false);
// Whether the font has signs at the places of letters, so that programs must know that.
bool isSymbolFont(std::u16string_view name);

// A word with its number, which is rounded and brought into the range.
std::string rtfWord(std::string_view word, std::int64_t number);
std::string rtfTwips(std::string_view word, Emu length);

// Writes formatting as words, and gives numbers to the fonts and colors that it meets. A word is written for
// each field that has a value, but for the style and the list.
class RtfLookWriter {
public:
    std::string characters(const RunProps& props);
    std::string paragraph(const ParagraphProps& props);
    std::string border(const Border& border);
    // The words for how much of a color covers which other one.
    std::string shading(const Shading& shading, std::string_view percent, std::string_view color,
                        std::string_view fill);

    // `isSign`: the font of RunProps::symbolFont, which has signs whatever its name.
    int fontNumber(const std::u16string& name, bool isSign = false);
    std::string fontTable() const;
    std::string colorTable() const;

    // Whether there was a language that has no number.
    bool hasLostLanguage() const { return hasLostLanguage_; }

private:
    int colorNumber(const Color& color);
    std::string languages(const RunProps& props);

    std::map<std::pair<std::u16string, bool>, int> fonts_; // by the name, and whether it has signs
    std::map<std::uint32_t, int> colors_;
    bool hasLostLanguage_ = false;
};

// Without the values that hold after \plain or \pard. For effective properties.
RunProps withoutUsual(RunProps props);
ParagraphProps withoutUsual(ParagraphProps props);

} // namespace de
