#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"
#include "io/docx/property_writers.h"
#include "io/docx/revision_reader.h"
#include "io/docx/story_reader.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace de {

namespace {

using SectionRule = ChildRule<SectionProps>;
using NoteRule = ChildRule<NoteNumbering>;

constexpr Emu smallestPage = 91440;       // 0.1 inches (SPEC 8.6)
constexpr std::uint32_t mostColumns = 45; // that Word allows

template <StoryKind Kind> void readReference(PropElement& element, SectionProps& props) {
    constexpr bool isHeader = Kind == StoryKind::Header;
    const std::string_view type = element.peek("type").value_or("default");
    std::optional<StoryId>* story = nullptr;
    if (type == "default")
        story = isHeader ? &props.headerDefault : &props.footerDefault;
    else if (type == "first")
        story = isHeader ? &props.headerFirst : &props.footerFirst;
    else if (type == "even")
        story = isHeader ? &props.headerEven : &props.footerEven;
    if (story == nullptr) {
        element.keep();
        return;
    }
    if (story->has_value()) {
        element.part().document.add(LossSeverity::Approximated, LossCode::Repeated,
                                    std::string(element.element().name()) + " " + std::string(type));
        element.handOver();
        return;
    }
    *story = readHeader(element.part(), element.peek("id", relationshipUri).value_or(""), Kind);
    if (!story->has_value()) {
        element.keep();
        return;
    }
    element.take("type");
    element.take("id", relationshipUri);
}

void readStart(PropElement& element, SectionProps& props) {
    props.start = element.takeName("val", sectionStartNames);
}

void readPageSize(PropElement& element, SectionProps& props) {
    props.pageWidth = element.takeLength("w", twip, smallestPage, longest);
    props.pageHeight = element.takeLength("h", twip, smallestPage, longest);
    const auto orientation = element.peek("orient");
    if (orientation == "landscape" || orientation == "portrait") {
        props.landscape = orientation == "landscape";
        element.take("orient");
    }
}

void readMargins(PropElement& element, SectionProps& props) {
    props.marginTop = element.takeLength("top", twip, -longest, longest);
    props.marginRight = element.takeLength("right", twip, 0, longest);
    props.marginBottom = element.takeLength("bottom", twip, -longest, longest);
    props.marginLeft = element.takeLength("left", twip, 0, longest);
    props.marginHeader = element.takeLength("header", twip, 0, longest);
    props.marginFooter = element.takeLength("footer", twip, 0, longest);
    props.gutter = element.takeLength("gutter", twip, 0, longest);
}

void readPageNumbers(PropElement& element, SectionProps& props) {
    props.pageNumberFormat = element.takeName("fmt", numberFormatNames);
    if (const auto start = element.takeNumber("start", 0, INT32_MAX))
        props.pageNumberStart = static_cast<std::uint32_t>(*start);
}

void readColumn(PropElement& element, std::vector<Column>& columns) {
    Column column;
    column.width = element.takeLength("w", twip, 0, longest).value_or(0);
    column.spaceAfter = element.takeLength("space", twip, 0, longest).value_or(0);
    columns.push_back(column);
}

void readColumns(PropElement& element, SectionProps& props) {
    if (const auto count = element.takeNumber("num", 1, mostColumns))
        props.columnCount = static_cast<std::uint32_t>(*count);
    props.columnSpacing = element.takeLength("space", twip, 0, longest);
    props.columnSeparator = element.takeFlag("sep");
    if (element.takeFlag("equalWidth") != false)
        return; // widths that do not count then stay as they are
    std::vector<Column> columns;
    element.children(columnRules(), columns);
    if (!columns.empty())
        props.unequalColumns = std::move(columns);
}

void readNotes(PropElement& element, SectionProps& props) { element.children(noteRules(), props.footnotes); }

void writeStart(const SectionProps& props, PropDraft& around, std::string_view name) {
    if (props.start)
        writeValue(around, name, nameOf(*props.start, sectionStartNames));
}

void writeLengths(PropDraft& element,
                  std::initializer_list<std::pair<std::string_view, std::optional<Emu>>> lengths) {
    for (const auto& [name, length] : lengths)
        if (length)
            element.attribute(name, inUnits(*length, twip));
}

void writePageSize(const SectionProps& props, PropDraft& around, std::string_view name) {
    PropDraft& size = around.add(name);
    writeLengths(size, {{"w", props.pageWidth}, {"h", props.pageHeight}});
    if (props.landscape)
        size.attribute("orient", *props.landscape ? "landscape" : "portrait");
}

// All of them are required. One that is not set is written as what the layout takes for it.
void writeMargins(const SectionProps& props, PropDraft& around, std::string_view name) {
    const std::array margins{props.marginTop,    props.marginRight,  props.marginBottom, props.marginLeft,
                             props.marginHeader, props.marginFooter, props.gutter};
    if (std::ranges::none_of(margins, [](const auto& each) { return each.has_value(); }))
        return;
    constexpr Emu inch = 914400;
    writeLengths(around.add(name), {{"top", props.marginTop.value_or(inch)},
                                    {"right", props.marginRight.value_or(inch)},
                                    {"bottom", props.marginBottom.value_or(inch)},
                                    {"left", props.marginLeft.value_or(inch)},
                                    {"header", props.marginHeader.value_or(inch / 2)},
                                    {"footer", props.marginFooter.value_or(inch / 2)},
                                    {"gutter", props.gutter.value_or(0)}});
}

void writePageNumbers(const SectionProps& props, PropDraft& around, std::string_view name) {
    PropDraft& numbers = around.add(name);
    if (props.pageNumberFormat)
        numbers.attribute("fmt", nameOf(*props.pageNumberFormat, numberFormatNames));
    if (props.pageNumberStart)
        numbers.attribute("start", std::int64_t{*props.pageNumberStart});
}

void writeColumnList(const std::vector<Column>& columns, PropDraft& around, std::string_view name) {
    for (const Column& column : columns) {
        PropDraft& element = around.add(name);
        element.attribute("w", inUnits(column.width, twip));
        if (column.spaceAfter != 0)
            element.attribute("space", inUnits(column.spaceAfter, twip));
    }
}

void writeColumns(const SectionProps& props, PropDraft& around, std::string_view name) {
    PropDraft& columns = around.add(name, &placeIn<&columnRules>);
    if (props.columnCount)
        columns.attribute("num", std::int64_t{*props.columnCount});
    writeLengths(columns, {{"space", props.columnSpacing}});
    if (props.columnSeparator)
        columns.attribute("sep", *props.columnSeparator ? "1" : "0");
    if (props.unequalColumns && !props.unequalColumns->empty()) {
        columns.attribute("equalWidth", "0");
        columns.children(columnRules(), *props.unequalColumns);
    }
}

void writeNotes(const SectionProps& props, PropDraft& around, std::string_view name) {
    around.add(name, &placeIn<&noteRules>).children(noteRules(), props.footnotes);
}

constexpr std::array rulesOfSection{
    SectionRule{"headerReference", {&readReference<StoryKind::Header>}, true},
    SectionRule{"footerReference", {&readReference<StoryKind::Footer>}, true}, // the two in any order
    SectionRule{"footnotePr", {&readNotes, &writeNotes}},
    SectionRule{"endnotePr"},
    SectionRule{"type", {&readStart, &writeStart}},
    SectionRule{"pgSz", {&readPageSize, &writePageSize}},
    SectionRule{"pgMar", {&readMargins, &writeMargins}},
    SectionRule{"paperSrc"},
    SectionRule{"pgBorders", {}, false, true},
    SectionRule{"lnNumType", {}, false, true},
    SectionRule{"pgNumType", {&readPageNumbers, &writePageNumbers}},
    SectionRule{"cols", {&readColumns, &writeColumns}},
    SectionRule{"formProt"},
    SectionRule{"vAlign", {}, false, true},
    SectionRule{"noEndnote"},
    SectionRule{"titlePg",
                {&readFlag<SectionProps, &SectionProps::differentFirstPage>,
                 &writeFlag<SectionProps, &SectionProps::differentFirstPage>}},
    SectionRule{"textDirection", {}, false, true},
    SectionRule{"bidi", {}, false, true},
    SectionRule{"rtlGutter", {}, false, true},
    SectionRule{"docGrid"},
    SectionRule{"printerSettings"},
    SectionRule{"sectPrChange"}};

constexpr std::array oneColumn{ChildRule<std::vector<Column>>{"col", {&readColumn, &writeColumnList}, true}};

constexpr std::array rulesOfNotes{
    NoteRule{"pos"},
    NoteRule{"numFmt",
             {&readName<NoteNumbering, NumberFormat, &NoteNumbering::format, numberFormatNames>,
              &writeName<NoteNumbering, NumberFormat, &NoteNumbering::format, numberFormatNames>}},
    NoteRule{"numStart",
             {&readCount<NoteNumbering, &NoteNumbering::start, 0, INT32_MAX>,
              &writeCount<NoteNumbering, &NoteNumbering::start>}},
    NoteRule{"numRestart",
             {&readName<NoteNumbering, NoteRestart, &NoteNumbering::restart, noteRestartNames>,
              &writeName<NoteNumbering, NoteRestart, &NoteNumbering::restart, noteRestartNames>}},
    NoteRule{"footnote"}}; // the separators, in w:settings only

constexpr std::array rulesOfDocument{ChildRule<DocSettings>{"background"}, ChildRule<DocSettings>{"body"}};

} // namespace

std::span<const ChildRule<DocSettings>> documentRules() { return rulesOfDocument; }
std::span<const SectionRule> sectionRules() { return rulesOfSection; }
std::span<const ChildRule<std::vector<Column>>> columnRules() { return oneColumn; }
std::span<const NoteRule> noteRules() { return rulesOfNotes; }

Ref<SectionProps> readSectionProps(const XmlElement& element, PartReading& part) {
    if (!element)
        return emptyOf<SectionProps>();
    SectionProps props = *readProps(element, part, sectionRules(), {"sectPrChange"});
    props.propsChange = readChange(element, "sectPrChange", part, sectionRules());
    return std::make_shared<const SectionProps>(std::move(props));
}

DocSettings readSettings(const XmlElement& root, PartReading& part) {
    DocSettings result;
    UnknownProps unknown; // stays in the part, which is not written anew
    for (XmlElement child = root.firstChild(); child; child = child.next()) {
        PropElement element(child, part, unknown);
        if (child.is(wordUri, "defaultTabStop")) {
            result.defaultTabStop =
                element.takeLength("val", twip, 0, longest).value_or(result.defaultTabStop);
        } else if (child.is(wordUri, "evenAndOddHeaders")) {
            result.evenAndOddHeaders = element.takeOnOff().value_or(false);
        } else if (child.is(wordUri, "trackRevisions")) {
            result.trackChanges = element.takeOnOff().value_or(false);
            if (result.trackChanges) // until M6, which records them
                part.document.add(LossSeverity::Preserved, LossCode::NotShown, child.name());
        } else if (child.is(wordUri, "documentProtection")) {
            const bool isWithoutRules =
                child.attribute(wordUri, "edit").value_or("none") == "none" &&
                !flagOf(child.attribute(wordUri, "formatting").value_or("0")).value_or(false);
            if (flagOf(child.attribute(wordUri, "enforcement").value_or("0")).value_or(false) &&
                !isWithoutRules)
                part.document.add(LossSeverity::Preserved, LossCode::NotShown, child.name());
        } else if (child.is(wordUri, "footnotePr")) {
            element.children(noteRules(), result.footnotes);
        } else if (child.is(wordUri, "mirrorMargins") && !isOff(child)) {
            part.document.add(LossSeverity::Preserved, LossCode::NotShown, child.name());
        }
    }
    return result;
}

} // namespace de
