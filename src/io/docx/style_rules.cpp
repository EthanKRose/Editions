#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace de {

namespace {

using StyleRule = ChildRule<Style>;
using PartRule = ChildRule<TablePartStyle>;
using SheetRule = ChildRule<StyleSheet>;

// The five elements with properties that a style and a part of a table style have.
template <class P> void readParagraph(PropElement& element, P& owner) {
    owner.paragraph = readParagraphProps(element.handOver(), element.part());
}
template <class P> void readRun(PropElement& element, P& owner) {
    owner.run = readRunProps(element.handOver(), element.part());
}
template <class P> void readTable(PropElement& element, P& owner) {
    owner.table = readTableProps(element.handOver(), element.part());
}
template <class P> void readRow(PropElement& element, P& owner) {
    owner.row = readRowProps(element.handOver(), element.part());
}
template <class P> void readCell(PropElement& element, P& owner) {
    owner.cell = readCellProps(element.handOver(), element.part());
}

template <bool Style::* Field> void readSwitch(PropElement& element, Style& style) {
    style.*Field = element.takeOnOff().value_or(false);
}

void readStyleTitle(PropElement& element, Style& style) {
    style.name = element.takeText("val").value_or(u"");
}

void readPriority(PropElement& element, Style& style) {
    if (const auto value = element.takeNumber("val", INT32_MIN, INT32_MAX))
        style.priority = static_cast<std::int32_t>(*value);
}

void readTablePart(PropElement& element, Style& style) {
    const auto part = element.takeName("type", tablePartNames);
    if (!part) {
        element.keep();
        return;
    }
    const XmlElement& xml = element.handOver();
    TablePartStyle result;
    PropElement all(xml, element.part(), result.unknown);
    all.take("type");
    result.part = *part;
    all.children(tablePartRules(), result);
    all.finish();
    style.parts.push_back(std::move(result));
}

void leaveOut(PropElement& element, Style& /*style*/) { element.handOver(); }

constexpr std::array rulesOfStyle{
    StyleRule{"name", &readStyleTitle},
    StyleRule{"aliases"},
    StyleRule{"basedOn", &readId<Style, &Style::basedOn>},
    StyleRule{"next", &readId<Style, &Style::next>},
    StyleRule{"link", &readId<Style, &Style::link>},
    StyleRule{"autoRedefine"},
    StyleRule{"hidden"},
    StyleRule{"uiPriority", &readPriority},
    StyleRule{"semiHidden", &readSwitch<&Style::hidden>},
    StyleRule{"unhideWhenUsed"},
    StyleRule{"qFormat", &readSwitch<&Style::quickStyle>},
    StyleRule{"locked"},
    StyleRule{"personal"},
    StyleRule{"personalCompose"},
    StyleRule{"personalReply"},
    StyleRule{"rsid", &leaveOut}, // an editing session, like the attributes w:rsid*
    StyleRule{"pPr", &readParagraph<Style>},
    StyleRule{"rPr", &readRun<Style>},
    StyleRule{"tblPr", &readTable<Style>},
    StyleRule{"trPr", &readRow<Style>},
    StyleRule{"tcPr", &readCell<Style>},
    StyleRule{"tblStylePr", &readTablePart, true}};

constexpr std::array rulesOfPart{
    PartRule{"pPr", &readParagraph<TablePartStyle>}, PartRule{"rPr", &readRun<TablePartStyle>},
    PartRule{"tblPr", &readTable<TablePartStyle>}, PartRule{"trPr", &readRow<TablePartStyle>},
    PartRule{"tcPr", &readCell<TablePartStyle>}};

void readDefaultRun(PropElement& element, StyleSheet& sheet) {
    sheet.defaultRun = readRunProps(element.handOver(), element.part());
}
void readDefaultParagraph(PropElement& element, StyleSheet& sheet) {
    sheet.defaultParagraph = readParagraphProps(element.handOver(), element.part());
}

constexpr std::array rulesOfSheet{SheetRule{"docDefaults", &readInside<StyleSheet, &defaultRules>},
                                  SheetRule{"latentStyles"},
                                  SheetRule{"style", nullptr, true}}; // readStyles()
constexpr std::array rulesOfDefaults{
    SheetRule{"rPrDefault", &readInside<StyleSheet, &defaultRunRules>},
    SheetRule{"pPrDefault", &readInside<StyleSheet, &defaultParagraphRules>}};
constexpr std::array rulesOfDefaultRun{SheetRule{"rPr", &readDefaultRun}};
constexpr std::array rulesOfDefaultParagraph{SheetRule{"pPr", &readDefaultParagraph}};

Style readStyle(const XmlElement& element, PartReading& part) {
    Style style;
    PropElement all(element, part, style.unknown);
    style.kind = all.takeName("type", styleKindNames).value_or(StyleKind::Paragraph);
    style.id = legalUtf8(all.take("styleId").value_or(""));
    style.isDefault = all.takeFlag("default").value_or(false);
    style.custom = all.takeFlag("customStyle").value_or(false);
    all.children(styleRules(), style);
    all.finish();
    return style;
}

// Cuts each circle of `basedOn` at one place, and reports chains that no one follows to their end (4.4).
void repairChains(std::vector<Style>& styles, DocxReading& document) {
    std::unordered_map<std::string_view, std::size_t> byId;
    for (std::size_t i = 0; i < styles.size(); ++i)
        byId.emplace(styles[i].id, i);
    std::vector<std::size_t> lengths(styles.size()); // of the chain from each one; 0: not known yet
    std::vector<bool> isOnPath(styles.size());
    for (std::size_t start = 0; start < styles.size(); ++start) {
        std::vector<std::size_t> path;
        std::size_t length = 0; // of what follows the path
        for (std::size_t at = start;;) {
            path.push_back(at);
            isOnPath[at] = true;
            std::optional<StyleId>& basedOn = styles[at].basedOn;
            const auto base = basedOn ? byId.find(*basedOn) : byId.end();
            if (!basedOn || base == byId.end())
                break;
            if (isOnPath[base->second]) {
                document.add(LossSeverity::Approximated, LossCode::Repaired, "w:basedOn " + *basedOn);
                basedOn.reset();
                break;
            }
            at = base->second;
            length = lengths[at];
            if (length != 0)
                break;
        }
        for (; !path.empty(); path.pop_back()) {
            isOnPath[path.back()] = false;
            if (lengths[path.back()] == 0)
                lengths[path.back()] = ++length;
        }
    }
    for (const std::size_t length : lengths)
        if (length > document.limits.document.styleChain)
            document.add(LossSeverity::Approximated, LossCode::OutOfRange, "w:basedOn");
}

} // namespace

std::span<const StyleRule> styleRules() { return rulesOfStyle; }
std::span<const PartRule> tablePartRules() { return rulesOfPart; }
std::span<const SheetRule> styleSheetRules() { return rulesOfSheet; }
std::span<const SheetRule> defaultRules() { return rulesOfDefaults; }
std::span<const SheetRule> defaultRunRules() { return rulesOfDefaultRun; }
std::span<const SheetRule> defaultParagraphRules() { return rulesOfDefaultParagraph; }

StyleSheet readStyles(const XmlElement& root, PartReading& part) {
    DocxReading& document = part.document;
    StyleSheet sheet;
    PropElement all(root, part, sheet.unknown);
    all.children(styleSheetRules(), sheet, {"style"});
    all.finish();

    std::vector<Style> styles;
    for (XmlElement child = root.firstChild(); child; child = child.next()) {
        if (!child.is(wordUri, "style"))
            continue;
        document.checkStop();
        Style style = readStyle(child, part);
        if (style.id.empty())
            document.add(LossSeverity::Lost, LossCode::UnknownElement, child.name());
        else if (!document.styles.emplace(style.id, style.kind).second)
            document.add(LossSeverity::Approximated, LossCode::Repeated,
                         std::string(child.name()) + " " + style.id);
        else
            styles.push_back(std::move(style));
    }
    repairChains(styles, document);
    for (Style& style : styles)
        sheet.styles.push_back(std::make_shared<const Style>(std::move(style)));
    return sheet;
}

} // namespace de
