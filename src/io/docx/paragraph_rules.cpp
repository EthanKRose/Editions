#include "core/style/list_level.h"
#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"

#include <array>
#include <vector>

namespace de {

namespace {

using Rule = ChildRule<ParagraphProps>;

template <std::optional<bool> ParagraphProps::* Field> constexpr auto flag = &readFlag<ParagraphProps, Field>;
template <std::optional<Border> ParagraphProps::* Field>
constexpr auto border = &readBorder<ParagraphProps, Field>;

void readLevel(PropElement& element, ParagraphProps& props) {
    if (const auto level = element.takeNumber("val", 0, maxListLevel))
        props.numberingLevel = static_cast<std::uint32_t>(*level);
}

// A list that does not exist is none (SPEC 8.3).
void readList(PropElement& element, ParagraphProps& props) {
    const auto id = element.takeNumber("val", 0, INT32_MAX);
    if (!id)
        return;
    const NumId list{static_cast<std::uint64_t>(*id)};
    const bool isThere = list == NumId{} || element.part().document.lists.contains(list);
    props.numbering = isThere ? list : NumId{};
    if (!isThere)
        element.part().document.add(LossSeverity::Approximated, LossCode::MissingTarget,
                                    std::string(element.element().name()) + " " + std::to_string(*id));
}

void readNumbering(PropElement& element, ParagraphProps& props) {
    element.children(paragraphNumberRules(), props);
}

void readBorders(PropElement& element, ParagraphProps& props) {
    element.children(paragraphBorderRules(), props);
}

void readTab(PropElement& element, ParagraphProps& props) {
    const auto position = element.takeLength("pos", twip, -longest, longest);
    if (!position)
        return;
    TabStop stop;
    stop.position = *position;
    stop.kind = element.takeName("val", tabKindNames).value_or(TabKind::Start);
    stop.leader = element.takeName("leader", tabLeaderNames).value_or(TabLeader::None);
    props.tabs->push_back(stop);
}

void readTabs(PropElement& element, ParagraphProps& props) {
    props.tabs = std::vector<TabStop>{};
    element.children(tabRules(), props);
}

void readSpacing(PropElement& element, ParagraphProps& props) {
    props.spaceBefore = element.takeLength("before", twip, 0, longest);
    props.spaceBeforeAuto = element.takeFlag("beforeAutospacing");
    props.spaceAfter = element.takeLength("after", twip, 0, longest);
    props.spaceAfterAuto = element.takeFlag("afterAutospacing");
    if (!element.peek("line"))
        return;
    LineSpacing spacing;
    spacing.rule = element.takeName("lineRule", lineRuleNames).value_or(LineSpacingRule::Multiple);
    const auto value = spacing.rule == LineSpacingRule::Multiple
                           ? element.takeNumber("line", 0, longest / twip)
                           : element.takeLength("line", twip, 0, longest);
    if (value) {
        spacing.value = *value;
        props.lineSpacing = spacing;
    }
}

void readIndent(PropElement& element, ParagraphProps& props) {
    const auto either = [&](std::string_view name, std::string_view other) {
        const auto value = element.takeLength(name, twip, -longest, longest);
        return value ? value : element.takeLength(other, twip, -longest, longest);
    };
    props.indentStart = either("left", "start");
    props.indentEnd = either("right", "end");
    if (const auto hanging = element.takeLength("hanging", twip, 0, longest)) // beats firstLine
        props.indentFirstLine = -*hanging;
    else
        props.indentFirstLine = element.takeLength("firstLine", twip, 0, longest);
}

constexpr std::array rules{
    Rule{"pStyle", &readStyleName<ParagraphProps, &ParagraphProps::style, StyleKind::Paragraph>},
    Rule{"keepNext", flag<&ParagraphProps::keepWithNext>},
    Rule{"keepLines", flag<&ParagraphProps::keepLinesTogether>},
    Rule{"pageBreakBefore", flag<&ParagraphProps::pageBreakBefore>},
    Rule{"framePr"},
    Rule{"widowControl", flag<&ParagraphProps::widowControl>},
    Rule{"numPr", &readNumbering},
    Rule{"suppressLineNumbers"},
    Rule{"pBdr", &readBorders},
    Rule{"shd", &readShading<ParagraphProps, &ParagraphProps::shading>},
    Rule{"tabs", &readTabs},
    Rule{"suppressAutoHyphens"},
    Rule{"kinsoku"},
    Rule{"wordWrap"},
    Rule{"overflowPunct"},
    Rule{"topLinePunct"},
    Rule{"autoSpaceDE"},
    Rule{"autoSpaceDN"},
    Rule{"bidi", flag<&ParagraphProps::rightToLeft>},
    Rule{"adjustRightInd"},
    Rule{"snapToGrid"},
    Rule{"spacing", &readSpacing},
    Rule{"ind", &readIndent},
    Rule{"contextualSpacing", flag<&ParagraphProps::contextualSpacing>},
    Rule{"mirrorIndents"},
    Rule{"suppressOverlap"},
    Rule{"jc", &readName<ParagraphProps, Alignment, &ParagraphProps::alignment, alignmentNames>},
    Rule{"textDirection"},
    Rule{"textAlignment"},
    Rule{"textboxTightWrap"},
    Rule{"outlineLvl", &readCount<ParagraphProps, &ParagraphProps::outlineLevel, 0, 9>},
    Rule{"divId"},
    Rule{"cnfStyle"},
    Rule{"rPr"},    // of the mark: readParagraphLook()
    Rule{"sectPr"}, // the same
    Rule{"pPrChange"},
};

constexpr std::array numberRules{Rule{"ilvl", &readLevel}, Rule{"numId", &readList}, Rule{"numberingChange"},
                                 Rule{"ins"}};

constexpr std::array borderRules{Rule{"top", border<&ParagraphProps::borderTop>},
                                 Rule{"left", border<&ParagraphProps::borderStart>},
                                 Rule{"bottom", border<&ParagraphProps::borderBottom>},
                                 Rule{"right", border<&ParagraphProps::borderEnd>},
                                 Rule{"between", border<&ParagraphProps::borderBetween>},
                                 Rule{"bar"}};

constexpr std::array oneTab{Rule{"tab", &readTab, true}};

} // namespace

std::span<const Rule> paragraphRules() { return rules; }
std::span<const Rule> paragraphNumberRules() { return numberRules; }
std::span<const Rule> paragraphBorderRules() { return borderRules; }
std::span<const Rule> tabRules() { return oneTab; }

ParagraphProps readParagraphProps(const XmlElement& element, PartReading& part) {
    ParagraphProps result;
    PropElement all(element, part, result.unknown);
    all.children(paragraphRules(), result);
    all.finish();
    return result;
}

} // namespace de
