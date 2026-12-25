#include "io/base/unicode.h"
#include "io/docx/prop_writing.h"
#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"
#include "io/docx/property_writers.h"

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

template <class P> void writeParagraph(const P& owner, PropDraft& around, std::string_view name) {
    around.addProps<ParagraphProps, &paragraphRules>(name, *owner.paragraph);
}
template <class P> void writeRun(const P& owner, PropDraft& around, std::string_view name) {
    around.addProps<RunProps, &runRules>(name, *owner.run);
}
template <class P> void writeTable(const P& owner, PropDraft& around, std::string_view name) {
    around.addProps<TableProps, &tableRules>(name, *owner.table);
}
template <class P> void writeRow(const P& owner, PropDraft& around, std::string_view name) {
    around.addProps<RowProps, &rowRules>(name, *owner.row);
}
template <class P> void writeCell(const P& owner, PropDraft& around, std::string_view name) {
    around.addProps<CellProps, &cellRules>(name, *owner.cell);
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

template <bool Style::* Field>
void writeSwitch(const Style& style, PropDraft& around, std::string_view name) {
    if (style.*Field)
        writeOnOff(around, name, true);
}

void writeStyleTitle(const Style& style, PropDraft& around, std::string_view name) {
    writeValue(around, name, toUtf8(style.name));
}

void writePriority(const Style& style, PropDraft& around, std::string_view name) {
    if (style.priority)
        around.add(name).attribute("val", std::int64_t{*style.priority});
}

void writeTableParts(const Style& style, PropDraft& around, std::string_view name) {
    for (const TablePartStyle& each : style.parts) {
        PropDraft& element = around.add(name, &placeIn<&tablePartRules>);
        element.attribute("type", nameOf(each.part, tablePartNames));
        element.writing().fill<TablePartStyle, &tablePartRules>(element, each);
    }
}

void leaveOut(PropElement& element, Style& /*style*/) { element.handOver(); }

constexpr std::array rulesOfStyle{
    StyleRule{"name", {&readStyleTitle, &writeStyleTitle}},
    StyleRule{"aliases"},
    StyleRule{"basedOn", {&readId<Style, &Style::basedOn>, &writeId<Style, &Style::basedOn>}},
    StyleRule{"next", {&readId<Style, &Style::next>, &writeId<Style, &Style::next>}},
    StyleRule{"link", {&readId<Style, &Style::link>, &writeId<Style, &Style::link>}},
    StyleRule{"autoRedefine"},
    StyleRule{"hidden"},
    StyleRule{"uiPriority", {&readPriority, &writePriority}},
    StyleRule{"semiHidden", {&readSwitch<&Style::hidden>, &writeSwitch<&Style::hidden>}},
    StyleRule{"unhideWhenUsed"},
    StyleRule{"qFormat", {&readSwitch<&Style::quickStyle>, &writeSwitch<&Style::quickStyle>}},
    StyleRule{"locked"},
    StyleRule{"personal"},
    StyleRule{"personalCompose"},
    StyleRule{"personalReply"},
    StyleRule{"rsid", {&leaveOut}}, // an editing session, like the attributes w:rsid*
    StyleRule{"pPr", {&readParagraph<Style>, &writeParagraph<Style>}},
    StyleRule{"rPr", {&readRun<Style>, &writeRun<Style>}},
    StyleRule{"tblPr", {&readTable<Style>, &writeTable<Style>}},
    StyleRule{"trPr", {&readRow<Style>, &writeRow<Style>}},
    StyleRule{"tcPr", {&readCell<Style>, &writeCell<Style>}},
    StyleRule{"tblStylePr", {&readTablePart, &writeTableParts}, true}};

constexpr std::array rulesOfPart{
    PartRule{"pPr", {&readParagraph<TablePartStyle>, &writeParagraph<TablePartStyle>}},
    PartRule{"rPr", {&readRun<TablePartStyle>, &writeRun<TablePartStyle>}},
    PartRule{"tblPr", {&readTable<TablePartStyle>, &writeTable<TablePartStyle>}},
    PartRule{"trPr", {&readRow<TablePartStyle>, &writeRow<TablePartStyle>}},
    PartRule{"tcPr", {&readCell<TablePartStyle>, &writeCell<TablePartStyle>}}};

void readDefaultRun(PropElement& element, StyleSheet& sheet) {
    sheet.defaultRun = readRunProps(element.handOver(), element.part());
}
void readDefaultParagraph(PropElement& element, StyleSheet& sheet) {
    sheet.defaultParagraph = readParagraphProps(element.handOver(), element.part());
}

void writeDefaultRun(const StyleSheet& sheet, PropDraft& around, std::string_view name) {
    around.addProps<RunProps, &runRules>(name, *sheet.defaultRun);
}
void writeDefaultParagraph(const StyleSheet& sheet, PropDraft& around, std::string_view name) {
    around.addProps<ParagraphProps, &paragraphRules>(name, *sheet.defaultParagraph);
}
void writeStyles(const StyleSheet& sheet, PropDraft& around, std::string_view name) {
    for (const Ref<Style>& style : sheet.styles) {
        PropDraft& element = around.add(name, &placeIn<&styleRules>);
        element.attribute("type", nameOf(style->kind, styleKindNames));
        if (style->isDefault)
            element.attribute("default", "1");
        if (style->custom)
            element.attribute("customStyle", "1");
        element.attribute("styleId", style->id);
        element.writing().fill<Style, &styleRules>(element, *style);
    }
}

constexpr std::array rulesOfSheet{
    SheetRule{"docDefaults",
              {&readInside<StyleSheet, &defaultRules>, &writeInside<StyleSheet, &defaultRules>}},
    SheetRule{"latentStyles"}, SheetRule{"style", {nullptr, &writeStyles}, true}}; // readStyles()
constexpr std::array rulesOfDefaults{
    SheetRule{"rPrDefault",
              {&readInside<StyleSheet, &defaultRunRules>, &writeInside<StyleSheet, &defaultRunRules>}},
    SheetRule{
        "pPrDefault",
        {&readInside<StyleSheet, &defaultParagraphRules>, &writeInside<StyleSheet, &defaultParagraphRules>}}};
constexpr std::array rulesOfDefaultRun{SheetRule{"rPr", {&readDefaultRun, &writeDefaultRun}}};
constexpr std::array rulesOfDefaultParagraph{
    SheetRule{"pPr", {&readDefaultParagraph, &writeDefaultParagraph}}};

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
