#include "io/rtf/rtf_definitions.h"

#include "core/derived/field_instruction.h"
#include "core/style/list_level.h"
#include "core/style/overlay.h"
#include "core/text/legal_text.h"
#include "io/base/unicode.h"
#include "io/rtf/rtf_code_pages.h"
#include "io/rtf/rtf_names.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string_view>

namespace de {

namespace {

using LookField = RtfLook::Field;
using ParagraphField = RtfParagraph::Field;

constexpr Emu halfPoint = emuPerPoint / 2;

template <class T> Ref<T> share(T value) { return std::make_shared<const T>(std::move(value)); }

// Those that differ, with one that clears each that only `base` has.
std::vector<TabStop> tabDifference(const std::vector<TabStop>& wanted, const std::vector<TabStop>& base) {
    std::map<Emu, TabStop> left;
    for (const TabStop& each : base)
        left[each.position] = each;
    std::map<Emu, TabStop> result;
    for (const TabStop& each : wanted) {
        const auto same = left.find(each.position);
        if (same == left.end() || same->second != each)
            result[each.position] = each;
        if (same != left.end())
            left.erase(same);
    }
    for (const auto& [position, stop] : left)
        result.try_emplace(position, TabStop{position, TabKind::Clear, TabLeader::None});
    std::vector<TabStop> list;
    list.reserve(result.size());
    for (const auto& [position, stop] : result)
        list.push_back(stop);
    return list;
}

} // namespace

std::size_t bytesOf(const RunProps& props) {
    std::size_t result = sizeof(props);
    for (const auto* const font :
         {&props.fontAscii, &props.fontHighAnsi, &props.fontEastAsia, &props.fontComplex, &props.symbolFont})
        result += *font ? (*font)->size() * 2 : 0;
    return result + (props.style ? props.style->size() : 0);
}

std::size_t bytesOf(const ParagraphProps& props) {
    return sizeof(props) + (props.tabs ? props.tabs->size() * sizeof(TabStop) : 0) +
           (props.style ? props.style->size() : 0);
}

RtfDefinitions::RtfDefinitions(const Document& blank, bool keepsStyles, RtfBudget& budget)
    : keepsStyles_(keepsStyles), budget_(budget), sheet_(*blank.styles) {
    document_.styles = blank.styles;
    document_.numbering = blank.numbering;
    if (keepsStyles) {
        numbering_ = *blank.numbering;
        for (const NumberingInstance& each : numbering_.instances)
            lastList_ = std::max(lastList_, each.id.value);
        for (const AbstractNumbering& each : numbering_.abstracts)
            lastDefinition_ = std::max(lastDefinition_, each.id.value);
    }
    for (std::size_t i = 0; i < sheet_.styles.size(); ++i)
        places_.try_emplace(sheet_.styles[i]->id, i);
}

void RtfDefinitions::giveTo(Document& document) const {
    document.styles = document_.styles;
    document.numbering = share(numbering_);
}

// ---- Values ----------------------------------------------------------------------------------------------

Color RtfDefinitions::color(int number) const {
    const auto index = static_cast<std::size_t>(number);
    if (number < 0 || index >= colors.size() || !colors[index])
        return {};
    return {false, colors[index].value_or(0)};
}

std::optional<std::u16string> RtfDefinitions::font(int number) const {
    const auto found = fonts.find(number);
    return found == fonts.end() || found->second.name.empty() ? std::nullopt
                                                              : std::optional(found->second.name);
}

Border RtfDefinitions::border(const RtfBorder& said) const {
    if (said.style == BorderStyle::None)
        return {};
    return {said.style, eighthsOfBorder(said.width), fromTwips(said.space), color(said.color)};
}

Shading RtfDefinitions::shading(const RtfShade& said) const {
    constexpr int all = 10000;
    Shading result;
    result.fill = color(said.fill);
    if (said.percent <= 0)
        return result;
    result.color = color(said.color);
    result.pattern = said.percent >= all ? ShadingPattern::Solid : ShadingPattern::Percent;
    result.percent = static_cast<std::uint8_t>(said.percent >= all ? 0 : said.percent / 100);
    return result;
}

// As the writer says it, for each script. The font alone may be that of a text with signs in it.
bool RtfDefinitions::isSign(const RtfLook& said) const {
    if (!said.said.has(LookField::Font) || !said.said.has(LookField::HighFont) ||
        !said.said.has(LookField::EastFont) || said.said.has(LookField::OtherFont) ||
        said.highFont != said.font || said.eastFont != said.font)
        return false;
    const auto found = fonts.find(said.font);
    return found != fonts.end() && !found->second.name.empty() &&
           codePageOfCharset(found->second.charset.value_or(1)) == symbolCodePage;
}

RunProps RtfDefinitions::runOf(const RtfLook& said, bool all) const {
    RunProps result;
    const auto has = [&](LookField field) { return all || said.said.has(field); };
    const auto flag = [&](std::optional<bool>& into, LookField field) {
        if (has(field))
            into = said.flags.has(field);
    };
    const bool isRightToLeft = said.flags.has(LookField::RightToLeft);
    // The words of these are about the script of the direction, and with \a in front about the other one.
    const auto pair = [&](auto& latin, auto& complex, LookField field, LookField other, const auto& value,
                          const auto& otherValue) {
        auto& own = isRightToLeft ? complex : latin;
        auto& associated = isRightToLeft ? latin : complex;
        if (has(field))
            own = value;
        if (said.said.has(other))
            associated = otherValue;
        else if (has(field))
            associated = value;
    };
    pair(result.bold, result.boldComplex, LookField::Bold, LookField::OtherBold,
         said.flags.has(LookField::Bold), said.flags.has(LookField::OtherBold));
    pair(result.italic, result.italicComplex, LookField::Italic, LookField::OtherItalic,
         said.flags.has(LookField::Italic), said.flags.has(LookField::OtherItalic));
    pair(result.size, result.sizeComplex, LookField::Size, LookField::OtherSize, said.size * halfPoint,
         said.otherSize * halfPoint);
    // A font without a name counts as not said, as the writer could not say it either.
    const auto fontOr = [&](LookField field, int number, const std::optional<std::u16string>& usual) {
        const std::optional<std::u16string> own = said.said.has(field) ? font(number) : std::nullopt;
        return own ? own : usual;
    };
    const std::optional<std::u16string> main = has(LookField::Font) ? font(said.font) : std::nullopt;
    pair(result.fontAscii, result.fontComplex, LookField::Font, LookField::OtherFont, main,
         fontOr(LookField::OtherFont, said.otherFont, main));
    result.fontHighAnsi = fontOr(LookField::HighFont, said.highFont, result.fontAscii);
    result.fontEastAsia = fontOr(LookField::EastFont, said.eastFont, result.fontAscii);
    if (isSign(said)) {
        result.symbolFont = font(said.font);
        for (auto* each :
             {&result.fontAscii, &result.fontHighAnsi, &result.fontEastAsia, &result.fontComplex})
            each->reset();
    }

    flag(result.caps, LookField::Caps);
    flag(result.smallCaps, LookField::SmallCaps);
    flag(result.strike, LookField::Strike);
    flag(result.doubleStrike, LookField::DoubleStrike);
    flag(result.hidden, LookField::Hidden);
    flag(result.noSpellCheck, LookField::NoProof);
    flag(result.rightToLeft, LookField::RightToLeft);
    if (has(LookField::Underline))
        result.underline = said.underline == UnderlineStyle::None
                               ? Underline{UnderlineStyle::None, {}}
                               : Underline{said.underline, color(said.underlineColor)};
    if (has(LookField::Color))
        result.color = color(said.color);
    if (has(LookField::Shade))
        result.shading = shading(said.shade);
    if (has(LookField::Highlight)) {
        const Color wanted = color(said.highlight);
        const auto known = std::ranges::find(highlights, wanted.rgb, &RtfHighlight::rgb);
        const bool isKnown = !wanted.automatic && known != highlights.end();
        result.highlight = isKnown ? known->value : Highlight::None;
        if (!wanted.automatic && !isKnown)
            result.shading = Shading{ShadingPattern::Clear, 0, {}, wanted};
    }
    if (has(LookField::Vertical))
        result.verticalPosition = said.vertical;
    if (has(LookField::Raise))
        result.raise = said.raise * halfPoint;
    if (has(LookField::Spacing))
        result.letterSpacing = fromTwips(said.spacing);
    if (has(LookField::Kerning))
        result.kerningFrom = said.kerning * halfPoint;
    if (has(LookField::Scale))
        result.scalePercent = static_cast<std::uint32_t>(said.scale);
    const auto language = [&](std::optional<std::string>& into, LookField field, int number) {
        if (const std::string_view name = languageOf(number); said.said.has(field) && !name.empty())
            into = std::string(name);
    };
    language(result.language, LookField::Language, said.language);
    language(result.languageEastAsia, LookField::EastLanguage, said.eastLanguage);
    language(result.languageComplex, LookField::OtherLanguage, said.otherLanguage);
    return result;
}

ParagraphProps RtfDefinitions::paragraphOf(const RtfParagraph& said, bool all, NumId oldList) const {
    ParagraphProps result;
    const auto has = [&](ParagraphField field) { return all || said.said.has(field); };
    const auto flag = [&](std::optional<bool>& into, ParagraphField field) {
        if (has(field))
            into = said.flags.has(field);
    };
    const auto length = [&](std::optional<Emu>& into, ParagraphField field, int twips) {
        if (has(field))
            into = fromTwips(twips);
    };
    const bool isRightToLeft = said.flags.has(ParagraphField::RightToLeft);
    flag(result.keepWithNext, ParagraphField::KeepWithNext);
    flag(result.keepLinesTogether, ParagraphField::KeepTogether);
    flag(result.pageBreakBefore, ParagraphField::PageBreak);
    flag(result.contextualSpacing, ParagraphField::Contextual);
    flag(result.spaceBeforeAuto, ParagraphField::AutoBefore);
    flag(result.spaceAfterAuto, ParagraphField::AutoAfter);
    flag(result.rightToLeft, ParagraphField::RightToLeft);
    if (said.said.has(ParagraphField::Widows)) // else as the program that opens it likes
        result.widowControl = said.flags.has(ParagraphField::Widows);
    if (has(ParagraphField::Alignment)) {
        result.alignment = said.alignment;
        if (isRightToLeft && said.said.has(ParagraphField::Alignment)) {
            if (said.alignment == Alignment::Start)
                result.alignment = Alignment::End;
            else if (said.alignment == Alignment::End)
                result.alignment = Alignment::Start;
        }
    }
    const auto left = std::pair{ParagraphField::Left, said.left};
    const auto right = std::pair{ParagraphField::Right, said.right};
    const auto& [startField, start] = isRightToLeft ? right : left;
    const auto& [endField, end] = isRightToLeft ? left : right;
    length(result.indentStart, startField, start);
    length(result.indentEnd, endField, end);
    if (said.said.has(ParagraphField::Start))
        result.indentStart = fromTwips(said.start);
    if (said.said.has(ParagraphField::End))
        result.indentEnd = fromTwips(said.end);
    length(result.indentFirstLine, ParagraphField::First, said.first);
    length(result.spaceBefore, ParagraphField::Before, said.before);
    length(result.spaceAfter, ParagraphField::After, said.after);
    if (has(ParagraphField::Line)) {
        LineSpacing spacing;
        if (said.line != 0 && said.isLineMultiple)
            spacing.value = said.line < 0 ? -said.line : said.line;
        else if (said.line != 0)
            spacing = {said.line < 0 ? LineSpacingRule::Exactly : LineSpacingRule::AtLeast,
                       fromTwips(said.line < 0 ? -said.line : said.line)};
        result.lineSpacing = spacing;
    }
    if (has(ParagraphField::Tabs))
        result.tabs = *said.tabs.stops;
    if (has(ParagraphField::List)) {
        const auto list = lists_.find(said.list);
        result.numbering = list == lists_.end() ? NumId{} : list->second;
        result.numberingLevel = list == lists_.end() ? 0U : static_cast<std::uint32_t>(said.level);
    }
    if (oldList != NumId{} && result.numbering.value_or(NumId{}) == NumId{}) {
        result.numbering = oldList;
        result.numberingLevel = 0U;
    }
    if (has(ParagraphField::Outline))
        result.outlineLevel = static_cast<std::uint32_t>(said.outline);
    if (has(ParagraphField::Shade))
        result.shading = shading(said.shade);
    const auto edge = [&](std::optional<Border>& into, ParagraphField field, std::size_t index) {
        if (has(field))
            into = border(said.borders[index]);
    };
    edge(result.borderTop, ParagraphField::BorderTop, 0);
    edge(result.borderBottom, ParagraphField::BorderBottom, 1);
    edge(isRightToLeft ? result.borderEnd : result.borderStart, ParagraphField::BorderLeft, 2);
    edge(isRightToLeft ? result.borderStart : result.borderEnd, ParagraphField::BorderRight, 3);
    edge(result.borderBetween, ParagraphField::BorderBetween, 4);
    return result;
}

void RtfDefinitions::overlayLevel(ParagraphProps& base, NumId list, std::uint32_t level) const {
    const auto found = levels_.find(list.value);
    if (found != levels_.end() && level < found->second.size())
        overlay(base, *found->second[level]);
}

RtfDefinitions::Look RtfDefinitions::lookIn(const Document& document, const std::optional<StyleId>& style) {
    ParagraphProps props;
    props.style = style;
    Look result;
    result.all = resolver_.paragraph(document, share(props));
    props.numbering = NumId{};
    result.withoutLevel = resolver_.paragraph(document, share(props));
    return result;
}

ParagraphProps RtfDefinitions::differenceOf(ParagraphProps wanted, const Look& look) const {
    const ParagraphProps& base = *look.all;
    ParagraphProps below = base;
    const NumId list = wanted.numbering.value_or(base.numbering.value_or(NumId{}));
    const std::uint32_t level = wanted.numberingLevel.value_or(0);
    const bool isNew = list != base.numbering.value_or(NumId{}) ||
                       (list != NumId{} && wanted.numbering && level != base.numberingLevel.value_or(0));
    wanted.numbering.reset();
    wanted.numberingLevel.reset();
    if (isNew) {
        below = *look.withoutLevel;
        overlayLevel(below, list, level);
        wanted.numbering = list;
        if (list != NumId{})
            wanted.numberingLevel = level;
    }
    if (wanted.tabs) {
        wanted.tabs = tabDifference(*wanted.tabs, below.tabs.value_or(std::vector<TabStop>{}));
        if (wanted.tabs->empty())
            wanted.tabs.reset();
    }
    const auto drop = [&](auto... fields) {
        ((wanted.*fields == below.*fields ? (wanted.*fields).reset() : void()), ...);
    };
    using P = ParagraphProps;
    drop(&P::alignment, &P::indentStart, &P::indentEnd, &P::indentFirstLine, &P::spaceBefore, &P::spaceAfter,
         &P::spaceBeforeAuto, &P::spaceAfterAuto, &P::contextualSpacing, &P::lineSpacing, &P::keepWithNext,
         &P::keepLinesTogether, &P::pageBreakBefore, &P::widowControl, &P::outlineLevel, &P::borderTop,
         &P::borderBottom, &P::borderStart, &P::borderEnd, &P::borderBetween, &P::shading, &P::rightToLeft);
    return wanted;
}

Ref<ParagraphProps> RtfDefinitions::paragraph(const RtfParagraph& said, NumId oldList) {
    std::pair key{said, oldList};
    key.first.isInTable = false;
    key.first.oldList = 0;
    const auto found = paragraphs_.find(key);
    if (found != paragraphs_.end())
        return found->second;
    const auto style = said.style == 0 ? known_.end() : known_.find({false, said.style});
    ParagraphProps result = differenceOf(paragraphOf(said, !areStylesInherited, oldList),
                                         style == known_.end() ? normal_ : style->second.look);
    if (style != known_.end())
        result.style = style->second.id;
    budget_.spend(sizeof(key) + said.tabs.stops->size() * sizeof(TabStop) + bytesOf(result));
    return paragraphs_
        .emplace(std::move(key), result == ParagraphProps{} ? emptyOf<ParagraphProps>() : share(result))
        .first->second;
}

Ref<RunProps> RtfDefinitions::run(const RtfLook& said, int paragraphStyle) {
    std::pair key{paragraphStyle, said};
    const auto found = runs_.find(key);
    if (found != runs_.end())
        return found->second;
    const auto idOf = [&](bool isCharacter, int number) -> std::optional<StyleId> {
        const auto style = number == 0 ? known_.end() : known_.find({isCharacter, number});
        return style == known_.end() ? std::nullopt : std::optional(style->second.id);
    };
    RunProps ofCharacters;
    ofCharacters.style = idOf(true, said.style);
    const auto [base, isNew] = bases_.try_emplace({paragraphStyle, said.style});
    if (isNew) {
        ParagraphProps around;
        around.style = idOf(false, paragraphStyle);
        base->second = resolver_.run(document_, share(std::move(around)), share(ofCharacters));
        budget_.spend(3 * bytesOf(*base->second)); // the resolver remembers it too
    }
    RunProps result = runOf(said, !areStylesInherited);
    keepDifferent(result, *base->second);
    result.style = ofCharacters.style;
    budget_.spend(sizeof(key) + bytesOf(result));
    return runs_.emplace(std::move(key), result == RunProps{} ? emptyOf<RunProps>() : share(result))
        .first->second;
}

} // namespace de
