#include "io/rtf/rtf_look_writer.h"

#include "core/base/units.h"
#include "io/rtf/rtf_names.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr Emu halfPoint = emuPerPoint / 2;
constexpr std::int64_t mostTwips = std::int64_t{22} * 1440;

std::int64_t rounded(std::int64_t value, std::int64_t unit) {
    return value < 0 ? -rounded(-value, unit) : value / unit + (value % unit * 2 >= unit ? 1 : 0);
}

std::string flag(std::string_view word, const std::optional<bool>& value) {
    if (!value)
        return {};
    return "\\" + std::string(word) + (*value ? "" : "0");
}

std::string halfPoints(std::string_view word, Emu length) {
    return rtfWord(word, std::clamp<std::int64_t>(rounded(length, halfPoint), 0, 3276));
}

template <class T> void dropIf(std::optional<T>& value, const T& usual) {
    if (value == usual)
        value.reset();
}

} // namespace

std::string rtfText(std::u16string_view text, bool isAll) {
    std::string result;
    result.reserve(text.size());
    for (const char16_t each : text) {
        if (each == u'\t')
            result += "\\tab ";
        else if (each == u'\n')
            result += "\\line ";
        else if (each < 0x20 || each >= 0x7F || isAll)
            result += rtfWord("u", static_cast<std::int16_t>(each)) + "?";
        else {
            if (each == u'\\' || each == u'{' || each == u'}')
                result += '\\';
            result += static_cast<char>(each);
        }
    }
    return result;
}

bool isSymbolFont(std::u16string_view name) {
    constexpr std::array names{u"Symbol",      u"Wingdings", u"Wingdings 2",
                               u"Wingdings 3", u"Webdings",  u"ZapfDingbats"};
    return std::ranges::any_of(names, [&](std::u16string_view each) { return each == name; });
}

std::string rtfWord(std::string_view word, std::int64_t number) {
    return "\\" + std::string(word) + std::to_string(number);
}

std::string rtfTwips(std::string_view word, Emu length) {
    return rtfWord(word, std::clamp(rounded(length, emuPerTwip), -mostTwips, mostTwips));
}

// ---- Fonts and colors ------------------------------------------------------------------------------------

int RtfLookWriter::fontNumber(const std::u16string& name, bool isSign) {
    return fonts_.try_emplace({name, isSign || isSymbolFont(name)}, static_cast<int>(fonts_.size()))
        .first->second;
}

int RtfLookWriter::colorNumber(const Color& color) {
    if (color.automatic)
        return 0;
    return colors_.try_emplace(color.rgb & 0xFFFFFFU, static_cast<int>(colors_.size()) + 1).first->second;
}

std::string RtfLookWriter::fontTable() const {
    std::vector<const std::pair<std::u16string, bool>*> fonts(fonts_.size());
    for (const auto& [font, number] : fonts_)
        fonts[static_cast<std::size_t>(number)] = &font;
    std::string result = "{\\fonttbl";
    for (std::size_t i = 0; i < fonts.size(); ++i) {
        std::u16string name = fonts[i]->first;
        std::ranges::replace(name, u';', u' ');
        result += "{" + rtfWord("f", static_cast<std::int64_t>(i)) + "\\fnil" +
                  (fonts[i]->second ? "\\fcharset2 " : "\\fcharset0 ") + rtfText(name) + ";}";
    }
    return result + "}\n";
}

std::string RtfLookWriter::colorTable() const {
    std::vector<std::uint32_t> colors(colors_.size());
    for (const auto& [rgb, number] : colors_)
        colors[static_cast<std::size_t>(number) - 1] = rgb;
    std::string result = "{\\colortbl;";
    for (const std::uint32_t each : colors)
        result += rtfWord("red", each >> 16U) + rtfWord("green", each >> 8U & 0xFFU) +
                  rtfWord("blue", each & 0xFFU) + ";";
    return result + "}\n";
}

std::string RtfLookWriter::shading(const Shading& shading, std::string_view percent, std::string_view color,
                                   std::string_view fill) {
    std::string result;
    const int covered = shading.pattern == ShadingPattern::Solid     ? 100
                        : shading.pattern == ShadingPattern::Percent ? std::min<int>(shading.percent, 100)
                                                                     : 0;
    if (covered > 0)
        result = rtfWord(percent, std::int64_t{covered} * 100) + rtfWord(color, colorNumber(shading.color));
    return result + rtfWord(fill, colorNumber(shading.fill));
}

std::string RtfLookWriter::border(const Border& border) {
    if (border.style == BorderStyle::None)
        return "\\brdrnone";
    constexpr std::uint32_t mostWidth = 96;
    std::string result = "\\" + std::string(wordOf(borderWords, border.style)) +
                         rtfWord("brdrw", twipsOfBorder(std::min(border.eighthPoints, mostWidth)));
    if (border.space > 0)
        result += rtfWord("brsp", std::min<std::int64_t>(rounded(border.space, emuPerTwip), 620));
    return result + rtfWord("brdrcf", colorNumber(border.color));
}

// ---- Characters ------------------------------------------------------------------------------------------

std::string RtfLookWriter::languages(const RunProps& props) {
    std::string result;
    for (const auto& [word, language] :
         {std::pair("lang", &props.language), std::pair("langfe", &props.languageEastAsia),
          std::pair("alang", &props.languageComplex)}) {
        if (!*language || (*language)->empty())
            continue;
        if (const std::optional<int> number = numberOfLanguage(**language))
            result += rtfWord(word, *number);
        else
            hasLostLanguage_ = true;
    }
    return result;
}

std::string RtfLookWriter::characters(const RunProps& props) {
    const bool isRightToLeft = props.rightToLeft.value_or(false);
    // Words are about the script of the direction, and with an "a" in front about the other one.
    std::string own, other;
    const auto pair = [&](const auto& latin, const auto& complex, std::string_view word, const auto& write) {
        const auto& first = isRightToLeft ? complex : latin;
        const auto& second = isRightToLeft ? latin : complex;
        if (first)
            own += write(word, *first);
        if (second && second != first)
            other += write("a" + std::string(word), *second);
    };
    const auto writeFlag = [](std::string_view word, bool value) { return flag(word, value); };
    const auto writeFont = [this](std::string_view word, const std::u16string& name) {
        return rtfWord(word, fontNumber(name));
    };
    // Of all scripts, and each of them said: so the reader tells it from the font of a text.
    const std::optional<std::u16string>& sign = props.symbolFont;
    const int signFont = sign ? fontNumber(*sign, true) : 0;
    if (sign)
        own +=
            rtfWord("f", signFont) + rtfWord("hich\\af", signFont) + rtfWord("dbch\\af", signFont) + "\\loch";
    else
        pair(props.fontAscii, props.fontComplex, "f", writeFont);
    pair(props.size, props.sizeComplex, "fs",
         [](std::string_view word, Emu size) { return halfPoints(word, std::max(size, 2 * halfPoint)); });
    pair(props.bold, props.boldComplex, "b", writeFlag);
    pair(props.italic, props.italicComplex, "i", writeFlag);
    std::string result;
    if (!other.empty())
        result = std::string(isRightToLeft ? "\\ltrch" : "\\rtlch") + "\\fcs1" + other;
    if (!other.empty() || props.rightToLeft)
        result += std::string(isRightToLeft ? "\\rtlch" : "\\ltrch") + "\\fcs0";
    result += own;
    const bool hasHigh = !sign && props.fontHighAnsi && props.fontHighAnsi != props.fontAscii;
    const bool hasEast = !sign && props.fontEastAsia && props.fontEastAsia != props.fontAscii;
    if (hasHigh)
        result += rtfWord("hich\\af", fontNumber(*props.fontHighAnsi));
    if (hasEast)
        result += rtfWord("dbch\\af", fontNumber(*props.fontEastAsia));
    if (hasHigh || hasEast)
        result += "\\loch";

    result += flag("caps", props.caps) + flag("scaps", props.smallCaps) + flag("strike", props.strike);
    if (props.doubleStrike)
        result += rtfWord("striked", *props.doubleStrike ? 1 : 0);
    result += flag("v", props.hidden) + flag("noproof", props.noSpellCheck);
    if (props.underline) {
        result += "\\" + std::string(wordOf(underlineWords, props.underline->style));
        if (!props.underline->color.automatic)
            result += rtfWord("ulc", colorNumber(props.underline->color));
    }
    if (props.color)
        result += rtfWord("cf", colorNumber(*props.color));
    if (props.shading)
        result += shading(*props.shading, "chshdng", "chcfpat", "chcbpat") +
                  rtfWord("cb", colorNumber(props.shading->fill)); // for programs that know only this
    if (props.highlight) {
        const auto known = std::ranges::find(highlights, *props.highlight, &RtfHighlight::value);
        result += rtfWord("highlight", known == highlights.end() ? 0 : colorNumber(Color{false, known->rgb}));
    }
    if (props.verticalPosition)
        result += *props.verticalPosition == VerticalPosition::Superscript ? "\\super"
                  : *props.verticalPosition == VerticalPosition::Subscript ? "\\sub"
                                                                           : "\\nosupersub";
    if (props.raise)
        result += halfPoints(*props.raise < 0 ? "dn" : "up", *props.raise < 0 ? -*props.raise : *props.raise);
    if (props.letterSpacing)
        result += rtfTwips("expndtw", *props.letterSpacing);
    if (props.kerningFrom)
        result += halfPoints("kerning", *props.kerningFrom);
    if (props.scalePercent)
        result += rtfWord("charscalex", std::clamp<std::int64_t>(*props.scalePercent, 1, 600));
    return result + languages(props);
}

RunProps withoutUsual(RunProps props) {
    const auto dropPair = [](std::optional<bool>& latin, std::optional<bool>& complex) {
        if (!latin.value_or(false) && !complex.value_or(false)) {
            latin.reset();
            complex.reset();
        }
    };
    dropPair(props.bold, props.boldComplex);
    dropPair(props.italic, props.italicComplex);
    for (auto* each : {&props.caps, &props.smallCaps, &props.strike, &props.doubleStrike, &props.hidden,
                       &props.noSpellCheck, &props.rightToLeft})
        dropIf(*each, false);
    if (props.underline && props.underline->style == UnderlineStyle::None)
        props.underline.reset();
    dropIf(props.color, Color{});
    dropIf(props.highlight, Highlight::None);
    dropIf(props.shading, Shading{});
    dropIf(props.verticalPosition, VerticalPosition::Baseline);
    dropIf(props.raise, Emu{0});
    dropIf(props.letterSpacing, Emu{0});
    dropIf(props.kerningFrom, Emu{0});
    dropIf(props.scalePercent, std::uint32_t{100});
    return props;
}

// ---- Paragraphs ------------------------------------------------------------------------------------------

std::string RtfLookWriter::paragraph(const ParagraphProps& props) {
    const bool isRightToLeft = props.rightToLeft.value_or(false);
    std::string result;
    if (props.rightToLeft)
        result += isRightToLeft ? "\\rtlpar" : "\\ltrpar";
    if (props.alignment) {
        const Alignment side = *props.alignment;
        const bool isLeft = side == (isRightToLeft ? Alignment::End : Alignment::Start);
        result += side == Alignment::Center       ? "\\qc"
                  : side == Alignment::Justify    ? "\\qj"
                  : side == Alignment::Distribute ? "\\qd"
                  : isLeft                        ? "\\ql"
                                                  : "\\qr";
    }
    if (props.indentFirstLine)
        result += rtfTwips("fi", *props.indentFirstLine);
    if (props.indentStart)
        result +=
            rtfTwips(isRightToLeft ? "ri" : "li", *props.indentStart) + rtfTwips("lin", *props.indentStart);
    if (props.indentEnd)
        result += rtfTwips(isRightToLeft ? "li" : "ri", *props.indentEnd) + rtfTwips("rin", *props.indentEnd);
    if (props.spaceBefore)
        result += rtfTwips("sb", std::max(*props.spaceBefore, Emu{0}));
    if (props.spaceAfter)
        result += rtfTwips("sa", std::max(*props.spaceAfter, Emu{0}));
    if (props.spaceBeforeAuto)
        result += rtfWord("sbauto", *props.spaceBeforeAuto ? 1 : 0);
    if (props.spaceAfterAuto)
        result += rtfWord("saauto", *props.spaceAfterAuto ? 1 : 0);
    result += flag("contextualspace", props.contextualSpacing);
    if (props.lineSpacing) {
        const LineSpacing& line = *props.lineSpacing;
        const bool isMultiple = line.rule == LineSpacingRule::Multiple;
        std::int64_t number = isMultiple ? line.value : rounded(line.value, emuPerTwip);
        number = std::clamp<std::int64_t>(number, 0, mostTwips);
        if (number == 1000) // which means none
            ++number;
        result += rtfWord("sl", line.rule == LineSpacingRule::Exactly ? -number : number) +
                  rtfWord("slmult", isMultiple ? 1 : 0);
    }
    result += flag("keepn", props.keepWithNext) + flag("keep", props.keepLinesTogether) +
              flag("pagebb", props.pageBreakBefore);
    if (props.widowControl)
        result += *props.widowControl ? "\\widctlpar" : "\\nowidctlpar";
    if (props.outlineLevel)
        result += rtfWord("outlinelevel", std::min(*props.outlineLevel, 9U));
    for (const TabStop& each : props.tabs.value_or(std::vector<TabStop>{})) {
        if (each.kind == TabKind::Clear)
            continue;
        if (const std::string_view kind = wordOf(tabKindWords, each.kind); !kind.empty())
            result += "\\" + std::string(kind);
        if (const std::string_view leader = wordOf(tabLeaderWords, each.leader); !leader.empty())
            result += "\\" + std::string(leader);
        result += rtfTwips(each.kind == TabKind::Bar ? "tb" : "tx", each.position);
    }
    const std::array<std::pair<const char*, const std::optional<Border>*>, 5> edges{{
        {"\\brdrt", &props.borderTop},
        {"\\brdrb", &props.borderBottom},
        {isRightToLeft ? "\\brdrr" : "\\brdrl", &props.borderStart},
        {isRightToLeft ? "\\brdrl" : "\\brdrr", &props.borderEnd},
        {"\\brdrbtw", &props.borderBetween},
    }};
    for (const auto& [word, value] : edges)
        if (*value)
            result += word + border(**value);
    if (props.shading)
        result += shading(*props.shading, "shading", "cfpat", "cbpat");
    return result;
}

ParagraphProps withoutUsual(ParagraphProps props) {
    if (!props.rightToLeft.value_or(false))
        dropIf(props.alignment, Alignment::Start);
    for (auto* each :
         {&props.spaceBeforeAuto, &props.spaceAfterAuto, &props.contextualSpacing, &props.keepWithNext,
          &props.keepLinesTogether, &props.pageBreakBefore, &props.rightToLeft})
        dropIf(*each, false);
    for (auto* each : {&props.indentStart, &props.indentEnd, &props.indentFirstLine, &props.spaceBefore,
                       &props.spaceAfter})
        dropIf(*each, Emu{0});
    dropIf(props.lineSpacing, LineSpacing{});
    dropIf(props.outlineLevel, std::uint32_t{9});
    for (auto* each :
         {&props.borderTop, &props.borderBottom, &props.borderStart, &props.borderEnd, &props.borderBetween})
        if (*each && (*each)->style == BorderStyle::None)
            each->reset();
    dropIf(props.shading, Shading{});
    return props;
}

} // namespace de
