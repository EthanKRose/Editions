#include "core/style/list_level.h"
#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"
#include "io/docx/property_writers.h"

#include <array>
#include <vector>

namespace de {

namespace {

using Rule = ChildRule<ParagraphProps>;

template <std::optional<bool> ParagraphProps::* Field>
constexpr ChildAccess<ParagraphProps> flag{&readFlag<ParagraphProps, Field>,
                                           &writeFlag<ParagraphProps, Field>};
template <std::optional<Border> ParagraphProps::* Field>
constexpr ChildAccess<ParagraphProps> border{&readBorder<ParagraphProps, Field>,
                                             &writeBorder<ParagraphProps, Field>};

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

void readTab(PropElement& element, std::vector<TabStop>& tabs) {
    const auto position = element.takeLength("pos", twip, -longest, longest);
    if (!position)
        return;
    TabStop stop;
    stop.position = *position;
    stop.kind = element.takeName("val", tabKindNames).value_or(TabKind::Start);
    stop.leader = element.takeName("leader", tabLeaderNames).value_or(TabLeader::None);
    tabs.push_back(stop);
}

void readTabs(PropElement& element, ParagraphProps& props) {
    std::vector<TabStop> tabs;
    element.children(tabRules(), tabs);
    props.tabs = std::move(tabs);
}

void readSpacing(PropElement& element, ParagraphProps& props) {
    props.spaceBefore = element.takeLength("before", twip, 0, longest);
    props.spaceBeforeAuto = element.takeFlag("beforeAutospacing");
    props.spaceAfter = element.takeLength("after", twip, 0, longest);
    props.spaceAfterAuto = element.takeFlag("afterAutospacing");
    element.keepBeside("before", {"beforeLines"});
    element.keepBeside("after", {"afterLines"});
    if (!element.peek("line"))
        return;
    LineSpacing spacing;
    spacing.rule =
        lineRuleNames.find(element.peek("lineRule").value_or("auto")).value_or(LineSpacingRule::Multiple);
    const auto value = spacing.rule == LineSpacingRule::Multiple
                           ? element.takeNumber("line", 0, longest / twip)
                           : element.takeLength("line", twip, 0, longest);
    if (value) { // otherwise both stay
        element.takeName("lineRule", lineRuleNames);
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
    element.keepBeside("left", {"leftChars", "startChars"});
    element.keepBeside("start", {"leftChars", "startChars"});
    element.keepBeside("right", {"rightChars", "endChars"});
    element.keepBeside("end", {"rightChars", "endChars"});
    element.keepBeside("hanging", {"hangingChars", "firstLineChars"});
    element.keepBeside("firstLine", {"hangingChars", "firstLineChars"});
}

void writeLevel(const ParagraphProps& props, PropDraft& around, std::string_view name) {
    if (props.numberingLevel)
        around.add(name).attribute("val", std::int64_t{*props.numberingLevel});
}

void writeList(const ParagraphProps& props, PropDraft& around, std::string_view name) {
    if (props.numbering)
        around.add(name).attribute("val", static_cast<std::int64_t>(props.numbering->value));
}

void writeTab(const std::vector<TabStop>& tabs, PropDraft& around, std::string_view name) {
    for (const TabStop& tab : tabs) {
        PropDraft& stop = around.add(name);
        stop.attribute("val", nameOf(tab.kind, tabKindNames));
        if (tab.leader != TabLeader::None)
            stop.attribute("leader", nameOf(tab.leader, tabLeaderNames));
        stop.attribute("pos", inUnits(tab.position, twip));
    }
}

void writeTabs(const ParagraphProps& props, PropDraft& around, std::string_view name) {
    if (!props.tabs)
        return;
    PropDraft& tabs = around.add(name, &placeIn<&tabRules>);
    tabs.set();
    tabs.children(tabRules(), *props.tabs);
}

void writeSpacing(const ParagraphProps& props, PropDraft& around, std::string_view name) {
    PropDraft& spacing = around.add(name);
    if (props.spaceBefore)
        spacing.attribute("before", inUnits(*props.spaceBefore, twip));
    if (props.spaceBeforeAuto)
        spacing.attribute("beforeAutospacing", *props.spaceBeforeAuto ? "1" : "0");
    if (props.spaceAfter)
        spacing.attribute("after", inUnits(*props.spaceAfter, twip));
    if (props.spaceAfterAuto)
        spacing.attribute("afterAutospacing", *props.spaceAfterAuto ? "1" : "0");
    if (const auto& line = props.lineSpacing) {
        const bool isMultiple = line->rule == LineSpacingRule::Multiple;
        spacing.attribute("line", isMultiple ? line->value : inUnits(line->value, twip));
        spacing.attribute("lineRule", nameOf(line->rule, lineRuleNames));
    }
}

void writeIndent(const ParagraphProps& props, PropDraft& around, std::string_view name) {
    PropDraft& indent = around.add(name);
    if (props.indentStart)
        indent.attribute("left", inUnits(*props.indentStart, twip));
    if (props.indentEnd)
        indent.attribute("right", inUnits(*props.indentEnd, twip));
    if (props.indentFirstLine && *props.indentFirstLine < 0)
        indent.attribute("hanging", inUnits(-*props.indentFirstLine, twip));
    else if (props.indentFirstLine)
        indent.attribute("firstLine", inUnits(*props.indentFirstLine, twip));
}

constexpr std::array rules{
    Rule{"pStyle",
         {&readStyleName<ParagraphProps, &ParagraphProps::style, StyleKind::Paragraph>,
          &writeId<ParagraphProps, &ParagraphProps::style>}},
    Rule{"keepNext", flag<&ParagraphProps::keepWithNext>},
    Rule{"keepLines", flag<&ParagraphProps::keepLinesTogether>},
    Rule{"pageBreakBefore", flag<&ParagraphProps::pageBreakBefore>},
    Rule{"framePr", {}, false, true},
    Rule{"widowControl", flag<&ParagraphProps::widowControl>},
    Rule{"numPr",
         {&readInside<ParagraphProps, &paragraphNumberRules>,
          &writeInside<ParagraphProps, &paragraphNumberRules>}},
    Rule{"suppressLineNumbers"},
    Rule{"pBdr",
         {&readInside<ParagraphProps, &paragraphBorderRules>,
          &writeInside<ParagraphProps, &paragraphBorderRules>}},
    Rule{"shd",
         {&readShading<ParagraphProps, &ParagraphProps::shading>,
          &writeShading<ParagraphProps, &ParagraphProps::shading>}},
    Rule{"tabs", {&readTabs, &writeTabs}},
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
    Rule{"spacing", {&readSpacing, &writeSpacing}},
    Rule{"ind", {&readIndent, &writeIndent}},
    Rule{"contextualSpacing", flag<&ParagraphProps::contextualSpacing>},
    Rule{"mirrorIndents", {}, false, true},
    Rule{"suppressOverlap"},
    Rule{"jc",
         {&readName<ParagraphProps, Alignment, &ParagraphProps::alignment, alignmentNames>,
          &writeName<ParagraphProps, Alignment, &ParagraphProps::alignment, alignmentNames>}},
    Rule{"textDirection", {}, false, true},
    Rule{"textAlignment"},
    Rule{"textboxTightWrap"},
    Rule{"outlineLvl",
         {&readCount<ParagraphProps, &ParagraphProps::outlineLevel, 0, 9>,
          &writeCount<ParagraphProps, &ParagraphProps::outlineLevel>}},
    Rule{"divId"},
    Rule{"cnfStyle"},
    Rule{"rPr"},    // of the mark: readParagraphLook()
    Rule{"sectPr"}, // the same
    Rule{"pPrChange"},
};

constexpr std::array numberRules{Rule{"ilvl", {&readLevel, &writeLevel}},
                                 Rule{"numId", {&readList, &writeList}}, Rule{"numberingChange"},
                                 Rule{"ins"}};

constexpr std::array borderRules{Rule{"top", border<&ParagraphProps::borderTop>},
                                 Rule{"left", border<&ParagraphProps::borderStart>},
                                 Rule{"bottom", border<&ParagraphProps::borderBottom>},
                                 Rule{"right", border<&ParagraphProps::borderEnd>},
                                 Rule{"between", border<&ParagraphProps::borderBetween>},
                                 Rule{"bar"}};

constexpr std::array oneTab{ChildRule<std::vector<TabStop>>{"tab", {&readTab, &writeTab}, true}};

} // namespace

std::span<const Rule> paragraphRules() { return rules; }
std::span<const Rule> paragraphNumberRules() { return numberRules; }
std::span<const Rule> paragraphBorderRules() { return borderRules; }
std::span<const ChildRule<std::vector<TabStop>>> tabRules() { return oneTab; }

Ref<ParagraphProps> readParagraphProps(const XmlElement& element, PartReading& part) {
    return readProps(element, part, paragraphRules());
}

} // namespace de
