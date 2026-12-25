#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"
#include "io/docx/property_writers.h"

#include <array>
#include <cstdint>
#include <vector>

namespace de {

namespace {

using TableRule = ChildRule<TableProps>;
using RowRule = ChildRule<RowProps>;
using CellRule = ChildRule<CellProps>;

template <std::optional<Border> TableProps::* Field>
constexpr ChildAccess<TableProps> tableBorder{&readBorder<TableProps, Field>,
                                              &writeBorder<TableProps, Field>};
template <std::optional<Border> CellProps::* Field>
constexpr ChildAccess<CellProps> cellBorder{&readBorder<CellProps, Field>, &writeBorder<CellProps, Field>};

// A w:w in twips. One in another w:type is no length, and stays.
template <class P, std::optional<Emu> P::* Field, Emu Least> void readWidth(PropElement& element, P& props) {
    const auto type = element.peek("type");
    if (type && *type != "dxa" && *type != "nil")
        return;
    const bool isNone = type == "nil";
    const auto length = element.takeLength("w", twip, Least, longest);
    if (!length && !isNone)
        return;
    element.take("type");
    props.*Field = isNone ? 0 : *length;
}
template <class P, std::optional<Emu> P::* Field>
void writeWidth(const P& props, PropDraft& around, std::string_view name) {
    const std::optional<Emu>& value = props.*Field;
    if (!value)
        return;
    PropDraft& width = around.add(name);
    width.attribute("w", inUnits(*value, twip));
    width.attribute("type", "dxa");
}
template <std::optional<Emu> TableProps::* Field>
constexpr ChildAccess<TableProps> tableMargin{&readWidth<TableProps, Field, 0>,
                                              &writeWidth<TableProps, Field>};
template <std::optional<Emu> CellProps::* Field>
constexpr ChildAccess<CellProps> cellMargin{&readWidth<CellProps, Field, 0>, &writeWidth<CellProps, Field>};

template <class P, std::optional<TableWidth> P::* Field> void readAnyWidth(PropElement& element, P& props) {
    props.*Field = element.takeWidth();
}
template <class P, std::optional<TableWidth> P::* Field>
void writeAnyWidth(const P& props, PropDraft& around, std::string_view name) {
    const std::optional<TableWidth>& given = props.*Field;
    if (!given)
        return;
    const TableWidth& value = *given;
    PropDraft& width = around.add(name);
    width.attribute("w", value.kind == WidthKind::Length    ? inUnits(value.value, twip)
                         : value.kind == WidthKind::Percent ? value.value
                                                            : 0);
    width.attribute("type", nameOf(value.kind, widthKindNames));
}
template <class P, std::optional<TableWidth> P::* Field>
constexpr ChildAccess<P> anyWidth{&readAnyWidth<P, Field>, &writeAnyWidth<P, Field>};

void readLayout(PropElement& element, TableProps& props) {
    const auto type = element.peek("type");
    if (type != "fixed" && type != "autofit")
        return;
    props.fixedLayout = type == "fixed";
    element.take("type");
}

// Six attributes, or their bits in w:val, which older files have alone. The attributes win.
void readLook(PropElement& element, TableProps& props) {
    std::uint32_t bits = 0;
    if (const auto text = element.peek("val");
        text && !text->empty() && text->size() <= 4 &&
        text->find_first_not_of("0123456789abcdefABCDEF") == std::string_view::npos) {
        bits = static_cast<std::uint32_t>(std::stoul(std::string(*text), nullptr, 16));
        element.take("val");
    }
    const auto isSet = [&](std::string_view name, std::uint32_t bit) {
        return element.takeFlag(name).value_or((bits & bit) != 0);
    };
    TableLook look;
    look.firstRow = isSet("firstRow", 0x20);
    look.lastRow = isSet("lastRow", 0x40);
    look.firstColumn = isSet("firstColumn", 0x80);
    look.lastColumn = isSet("lastColumn", 0x100);
    look.rowBands = !isSet("noHBand", 0x200);
    look.columnBands = !isSet("noVBand", 0x400);
    props.look = look;
}

// Word writes a height without a rule for "at least".
void readHeight(PropElement& element, RowProps& props) {
    props.height = element.takeLength("val", twip, 0, longest);
    props.heightRule = element.takeName("hRule", heightRuleNames);
    if (props.height && !element.peek("hRule"))
        props.heightRule = HeightRule::AtLeast;
}

void readVerticalMerge(PropElement& element, CellProps& props) {
    const auto value = element.peek("val");
    if (value && *value != "restart" && *value != "continue")
        return;
    props.verticalMerge = value == "restart" ? VerticalMerge::Start : VerticalMerge::Continue;
    element.take("val");
}

// Read by the reader of the row, which joins the cells.
void readHorizontalMerge(PropElement& element, CellProps& /*props*/) { element.take("val"); }

void readGridColumn(PropElement& element, std::vector<Emu>& grid) {
    grid.push_back(element.takeLength("w", twip, 0, longest).value_or(0));
}

void writeLayout(const TableProps& props, PropDraft& around, std::string_view name) {
    if (props.fixedLayout)
        around.add(name).attribute("type", *props.fixedLayout ? "fixed" : "autofit");
}

void writeLook(const TableProps& props, PropDraft& around, std::string_view name) {
    if (!props.look)
        return;
    struct Bit {
        std::string_view name;
        unsigned bit;
        bool isSet;
    };
    const std::array bits{
        Bit{"firstRow", 0x20, props.look->firstRow},       Bit{"lastRow", 0x40, props.look->lastRow},
        Bit{"firstColumn", 0x80, props.look->firstColumn}, Bit{"lastColumn", 0x100, props.look->lastColumn},
        Bit{"noHBand", 0x200, !props.look->rowBands},      Bit{"noVBand", 0x400, !props.look->columnBands}};
    unsigned value = 0;
    for (const Bit& each : bits)
        value |= each.isSet ? each.bit : 0U;
    PropDraft& look = around.add(name);
    look.attribute("val", hexOf({false, value}).substr(2)); // four digits
    for (const Bit& each : bits)
        look.attribute(each.name, each.isSet ? "1" : "0");
}

void writeHeight(const RowProps& props, PropDraft& around, std::string_view name) {
    PropDraft& height = around.add(name);
    if (props.height)
        height.attribute("val", inUnits(*props.height, twip));
    if (props.heightRule)
        height.attribute("hRule", nameOf(*props.heightRule, heightRuleNames));
}

void writeVerticalMerge(const CellProps& props, PropDraft& around, std::string_view name) {
    if (props.verticalMerge)
        writeValue(around, name, *props.verticalMerge == VerticalMerge::Start ? "restart" : "continue");
}

void writeGridColumns(const std::vector<Emu>& grid, PropDraft& around, std::string_view name) {
    for (const Emu width : grid)
        around.add(name).attribute("w", inUnits(width, twip));
}

constexpr std::array rulesOfGrid{
    ChildRule<std::vector<Emu>>{"gridCol", {&readGridColumn, &writeGridColumns}, true},
    ChildRule<std::vector<Emu>>{"tblGridChange"}};

constexpr std::array rulesOfTable{
    TableRule{"tblStyle",
              {&readStyleName<TableProps, &TableProps::style, StyleKind::Table>,
               &writeId<TableProps, &TableProps::style>}},
    TableRule{"tblpPr", {}, false, true},
    TableRule{"tblOverlap"},
    TableRule{
        "bidiVisual",
        {&readFlag<TableProps, &TableProps::rightToLeft>, &writeFlag<TableProps, &TableProps::rightToLeft>}},
    TableRule{"tblStyleRowBandSize",
              {&readCount<TableProps, &TableProps::rowBandSize, 0, 1000>,
               &writeCount<TableProps, &TableProps::rowBandSize>}},
    TableRule{"tblStyleColBandSize",
              {&readCount<TableProps, &TableProps::columnBandSize, 0, 1000>,
               &writeCount<TableProps, &TableProps::columnBandSize>}},
    TableRule{"tblW", anyWidth<TableProps, &TableProps::width>},
    TableRule{"jc",
              {&readName<TableProps, Alignment, &TableProps::alignment, alignmentNames>,
               &writeName<TableProps, Alignment, &TableProps::alignment, alignmentNames>}},
    TableRule{"tblCellSpacing",
              {&readWidth<TableProps, &TableProps::cellSpacing, 0>,
               &writeWidth<TableProps, &TableProps::cellSpacing>}},
    TableRule{"tblInd",
              {&readWidth<TableProps, &TableProps::indent, -longest>,
               &writeWidth<TableProps, &TableProps::indent>}},
    TableRule{"tblBorders",
              {&readInside<TableProps, &tableBorderRules>, &writeInside<TableProps, &tableBorderRules>}},
    TableRule{
        "shd",
        {&readShading<TableProps, &TableProps::shading>, &writeShading<TableProps, &TableProps::shading>}},
    TableRule{"tblLayout", {&readLayout, &writeLayout}},
    TableRule{"tblCellMar",
              {&readInside<TableProps, &tableMarginRules>, &writeInside<TableProps, &tableMarginRules>}},
    TableRule{"tblLook", {&readLook, &writeLook}},
    TableRule{"tblCaption"},
    TableRule{"tblDescription"},
    TableRule{"tblPrChange"}};

constexpr std::array rulesOfTableBorders{TableRule{"top", tableBorder<&TableProps::borderTop>},
                                         TableRule{"start", {tableBorder<&TableProps::borderStart>.read}},
                                         TableRule{"left", tableBorder<&TableProps::borderStart>},
                                         TableRule{"bottom", tableBorder<&TableProps::borderBottom>},
                                         TableRule{"end", {tableBorder<&TableProps::borderEnd>.read}},
                                         TableRule{"right", tableBorder<&TableProps::borderEnd>},
                                         TableRule{"insideH", tableBorder<&TableProps::borderInsideH>},
                                         TableRule{"insideV", tableBorder<&TableProps::borderInsideV>}};

constexpr std::array rulesOfTableMargins{TableRule{"top", tableMargin<&TableProps::marginTop>},
                                         TableRule{"start", {tableMargin<&TableProps::marginStart>.read}},
                                         TableRule{"left", tableMargin<&TableProps::marginStart>},
                                         TableRule{"bottom", tableMargin<&TableProps::marginBottom>},
                                         TableRule{"end", {tableMargin<&TableProps::marginEnd>.read}},
                                         TableRule{"right", tableMargin<&TableProps::marginEnd>}};

constexpr std::uint32_t mostColumns = INT32_MAX; // the reader of the table refuses what is above the limit

constexpr std::array rulesOfRow{
    RowRule{"cnfStyle"},
    RowRule{"divId"},
    RowRule{"gridBefore",
            {&readCount<RowProps, &RowProps::gridBefore, 0, mostColumns>,
             &writeCount<RowProps, &RowProps::gridBefore>}},
    RowRule{"gridAfter",
            {&readCount<RowProps, &RowProps::gridAfter, 0, mostColumns>,
             &writeCount<RowProps, &RowProps::gridAfter>}},
    RowRule{"wBefore", anyWidth<RowProps, &RowProps::widthBefore>},
    RowRule{"wAfter", anyWidth<RowProps, &RowProps::widthAfter>},
    RowRule{"cantSplit",
            {&readFlag<RowProps, &RowProps::cantSplit>, &writeFlag<RowProps, &RowProps::cantSplit>}},
    RowRule{"trHeight", {&readHeight, &writeHeight}},
    RowRule{
        "tblHeader",
        {&readFlag<RowProps, &RowProps::repeatAsHeader>, &writeFlag<RowProps, &RowProps::repeatAsHeader>}},
    RowRule{"tblCellSpacing", {}, false, true},
    RowRule{"jc",
            {&readName<RowProps, Alignment, &RowProps::alignment, alignmentNames>,
             &writeName<RowProps, Alignment, &RowProps::alignment, alignmentNames>}},
    RowRule{"hidden", {}, false, true},
    RowRule{"ins"},
    RowRule{"del"},
    RowRule{"trPrChange"}};

constexpr std::array rulesOfCell{
    CellRule{"cnfStyle"},
    CellRule{"tcW", anyWidth<CellProps, &CellProps::width>},
    CellRule{"gridSpan",
             {&readCount<CellProps, &CellProps::gridSpan, 0, mostColumns>,
              &writeCount<CellProps, &CellProps::gridSpan>}},
    CellRule{"hMerge", {&readHorizontalMerge}},
    CellRule{"vMerge", {&readVerticalMerge, &writeVerticalMerge}},
    CellRule{"tcBorders",
             {&readInside<CellProps, &cellBorderRules>, &writeInside<CellProps, &cellBorderRules>}},
    CellRule{"shd",
             {&readShading<CellProps, &CellProps::shading>, &writeShading<CellProps, &CellProps::shading>}},
    CellRule{"noWrap", {&readFlag<CellProps, &CellProps::noWrap>, &writeFlag<CellProps, &CellProps::noWrap>}},
    CellRule{"tcMar", {&readInside<CellProps, &cellMarginRules>, &writeInside<CellProps, &cellMarginRules>}},
    CellRule{"textDirection", {}, false, true},
    CellRule{"tcFitText", {}, false, true},
    CellRule{
        "vAlign",
        {&readName<CellProps, VerticalAlignment, &CellProps::verticalAlignment, verticalAlignmentNames>,
         &writeName<CellProps, VerticalAlignment, &CellProps::verticalAlignment, verticalAlignmentNames>}},
    CellRule{"hideMark"},
    CellRule{"headers"},
    CellRule{"cellIns"},
    CellRule{"cellDel"},
    CellRule{"cellMerge"},
    CellRule{"tcPrChange"}};

constexpr std::array rulesOfCellBorders{CellRule{"top", cellBorder<&CellProps::borderTop>},
                                        CellRule{"start", {cellBorder<&CellProps::borderStart>.read}},
                                        CellRule{"left", cellBorder<&CellProps::borderStart>},
                                        CellRule{"bottom", cellBorder<&CellProps::borderBottom>},
                                        CellRule{"end", {cellBorder<&CellProps::borderEnd>.read}},
                                        CellRule{"right", cellBorder<&CellProps::borderEnd>},
                                        CellRule{"insideH", cellBorder<&CellProps::borderInsideH>},
                                        CellRule{"insideV", cellBorder<&CellProps::borderInsideV>},
                                        CellRule{"tl2br", {}, false, true},
                                        CellRule{"tr2bl", {}, false, true}};

constexpr std::array rulesOfCellMargins{CellRule{"top", cellMargin<&CellProps::marginTop>},
                                        CellRule{"start", {cellMargin<&CellProps::marginStart>.read}},
                                        CellRule{"left", cellMargin<&CellProps::marginStart>},
                                        CellRule{"bottom", cellMargin<&CellProps::marginBottom>},
                                        CellRule{"end", {cellMargin<&CellProps::marginEnd>.read}},
                                        CellRule{"right", cellMargin<&CellProps::marginEnd>}};

} // namespace

std::span<const ChildRule<std::vector<Emu>>> gridRules() { return rulesOfGrid; }
std::span<const TableRule> tableRules() { return rulesOfTable; }
std::span<const TableRule> tableBorderRules() { return rulesOfTableBorders; }
std::span<const TableRule> tableMarginRules() { return rulesOfTableMargins; }
std::span<const RowRule> rowRules() { return rulesOfRow; }
std::span<const CellRule> cellRules() { return rulesOfCell; }
std::span<const CellRule> cellBorderRules() { return rulesOfCellBorders; }
std::span<const CellRule> cellMarginRules() { return rulesOfCellMargins; }

Ref<TableProps> readTableProps(const XmlElement& element, PartReading& part) {
    return readProps(element, part, tableRules());
}
Ref<RowProps> readRowProps(const XmlElement& element, PartReading& part) {
    return readProps(element, part, rowRules());
}
Ref<CellProps> readCellProps(const XmlElement& element, PartReading& part) {
    return readProps(element, part, cellRules());
}

} // namespace de
