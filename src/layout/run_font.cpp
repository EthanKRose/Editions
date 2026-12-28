#include "layout/run_font.h"

#include "core/model/inline.h"
#include "core/text/graphemes.h"
#include "layout/region.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace de {

namespace {

struct Range {
    char32_t first, last;
    std::optional<FontSlot> slot;
};

// In order. What is not here is HighAnsi.
constexpr Range ranges[] = {
    {0x0300, 0x036F, {}},                 // combining marks
    {0x0590, 0x109F, FontSlot::Complex},  // Hebrew, Arabic, the scripts of India, Thai, Tibetan, Myanmar
    {0x1100, 0x11FF, FontSlot::EastAsia}, // Hangul letters
    {0x1780, 0x18AF, FontSlot::Complex},  // Khmer, Mongolian
    {0x1900, 0x1AAF, FontSlot::Complex},  // Limbu to Tai Tham
    {0x1AB0, 0x1AFF, {}},                 // combining marks
    {0x1B00, 0x1C7F, FontSlot::Complex},  // Balinese to Ol Chiki
    {0x1CD0, 0x1CFF, FontSlot::Complex},  // Vedic signs
    {0x1DC0, 0x1DFF, {}},                 // combining marks
    {0x200C, 0x200F, {}},                 // joiners and direction marks
    {0x20D0, 0x20FF, {}},                 // combining marks for symbols
    {0x2E80, 0xA4CF, FontSlot::EastAsia}, // Chinese, Japanese, Yi
    {0xA880, 0xA95F, FontSlot::Complex},  // Saurashtra to Rejang
    {0xA960, 0xA97F, FontSlot::EastAsia}, // Hangul letters
    {0xA980, 0xAADF, FontSlot::Complex},  // Javanese to Tai Viet
    {0xABC0, 0xABFF, FontSlot::Complex},  // Meetei Mayek
    {0xAC00, 0xD7FF, FontSlot::EastAsia}, // Hangul
    {0xF900, 0xFAFF, FontSlot::EastAsia}, // compatible Chinese characters
    {0xFB1D, 0xFDFF, FontSlot::Complex},  // forms of Hebrew and Arabic letters
    {0xFE00, 0xFE0F, {}},                 // variation selectors
    {0xFE20, 0xFE2F, {}},                 // halves of combining marks
    {0xFE30, 0xFE6F, FontSlot::EastAsia}, // vertical and small forms
    {0xFE70, 0xFEFE, FontSlot::Complex},  // forms of Arabic letters
    {0xFF00, 0xFFEF, FontSlot::EastAsia}, // full and half width
    {objectCharacter, objectCharacter, FontSlot::Ascii},
    {0x10800, 0x11FFF, FontSlot::Complex},  // old scripts from right to left, scripts of India
    {0x16FE0, 0x18DFF, FontSlot::EastAsia}, // Tangut and Khitan
    {0x1AFF0, 0x1B2FF, FontSlot::EastAsia}, // more kana, Nushu
    {0x1E800, 0x1EFFF, FontSlot::Complex},  // more scripts from right to left
    {0x1F3FB, 0x1F3FF, {}},                 // skin tones
    {0x20000, 0x3FFFF, FontSlot::EastAsia}, // more Chinese characters
    {0xE0000, 0xE0FFF, {}},                 // tags and more variation selectors
};

template <class T> T valueOf(const std::optional<T>& value) { return value.value_or(T{}); }

} // namespace

std::optional<FontSlot> fontSlot(char32_t codePoint) {
    if (codePoint < 0x80)
        return FontSlot::Ascii;
    if (codePoint < ranges[0].first)
        return FontSlot::HighAnsi;
    const auto* range = std::ranges::lower_bound(ranges, codePoint, {}, &Range::last);
    if (range == std::end(ranges) || codePoint < range->first)
        return FontSlot::HighAnsi;
    return range->slot;
}

StyledSpan spanFor(const RunProps& run, FontSlot slot, bool isSmall) {
    const bool isComplex = slot == FontSlot::Complex, isEastAsian = slot == FontSlot::EastAsia;
    StyledSpan result;
    result.font.family = valueOf(isComplex                    ? run.fontComplex
                                 : isEastAsian                ? run.fontEastAsia
                                 : slot == FontSlot::HighAnsi ? run.fontHighAnsi
                                                              : run.fontAscii);
    if (run.symbolFont)
        result.font.family = *run.symbolFont;
    result.font.size = valueOf(isComplex ? run.sizeComplex : run.size);
    const Emu kerningFrom = valueOf(run.kerningFrom); // 0 is never
    result.font.kerning = kerningFrom > 0 && result.font.size >= kerningFrom;
    if (const std::uint32_t percent = valueOf(run.scalePercent); percent > 0)
        result.font.stretch = static_cast<int>(std::min(percent, 600U)); // as far as Word goes
    // The usual size where the font does not say one. Divided first: the size may be any number.
    if (run.verticalPosition.value_or(VerticalPosition::Baseline) != VerticalPosition::Baseline)
        result.font.size = result.font.size / 3 * 2;
    if (isSmall)
        result.font.size = result.font.size / 5 * 4;
    result.font.weight = valueOf(isComplex ? run.boldComplex : run.bold) ? 700 : 400;
    result.font.italic = valueOf(isComplex ? run.italicComplex : run.italic);
    result.letterSpacing = valueOf(run.letterSpacing);
    result.language = valueOf(isComplex     ? run.languageComplex
                              : isEastAsian ? run.languageEastAsia
                                            : run.language);
    return result;
}

Emu fullSize(Emu size, bool isSmall) { return isSmall ? size / 4 * 5 : size; }

LabelText labelText(std::u16string_view text, const RunProps& look) {
    const FontSlot slot = fontSlot(text.empty() ? u' ' : text.front()).value_or(FontSlot::Ascii);
    const auto lengthOf = [](std::u16string_view part) { return static_cast<std::uint32_t>(part.size()); };
    LabelText result{std::u16string(text), {}, spanFor(look, slot).font};
    const bool isCaps = look.caps.value_or(false);
    std::vector<UpperText::Part> parts;
    if (isCaps || look.smallCaps.value_or(false)) {
        UpperText upper = upperCase(text);
        result.text = std::move(upper.text);
        parts = std::move(upper.parts);
    } else if (!text.empty()) {
        parts.push_back({lengthOf(text), lengthOf(text), false});
    }
    std::uint32_t end = 0;
    for (const UpperText::Part& part : parts) {
        StyledSpan span = spanFor(look, slot, part.isChanged && !isCaps);
        span.begin = end;
        span.end = end += part.upperLength;
        result.spans.push_back(std::move(span));
    }
    return result;
}

Emu baselineShift(const RunProps& run, Emu size) {
    const VerticalPosition position = run.verticalPosition.value_or(VerticalPosition::Baseline);
    const Emu own = position == VerticalPosition::Superscript ? size / 2
                    : position == VerticalPosition::Subscript ? -(size / 4)
                                                              : 0;
    return std::clamp(own, -maxLength, maxLength) + limited(run.raise.value_or(0), -maxLength);
}

} // namespace de
