#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"

#include <array>
#include <cstdint>
#include <vector>

namespace de {

namespace {

using TableRule = ChildRule<TableProps>;
using RowRule = ChildRule<RowProps>;
using CellRule = ChildRule<CellProps>;

template <std::optional<Border> TableProps::* Field>
constexpr auto tableBorder = &readBorder<TableProps, Field>;
template <std::optional<Border> CellProps::* Field> constexpr auto cellBorder = &readBorder<CellProps, Field>;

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
template <std::optional<Emu> TableProps::* Field>
constexpr auto tableMargin = &readWidth<TableProps, Field, 0>;
template <std::optional<Emu> CellProps::* Field> constexpr auto cellMargin = &readWidth<CellProps, Field, 0>;

template <class P, std::optional<TableWidth> P::* Field> void readAnyWidth(PropElement& element, P& props) {
    props.*Field = element.takeWidth();
}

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

constexpr std::array rulesOfGrid{ChildRule<std::vector<Emu>>{"gridCol", &readGridColumn, true},
                                 ChildRule<std::vector<Emu>>{"tblGridChange"}};

constexpr std::array rulesOfTable{
    TableRule{"tblStyle", &readStyleName<TableProps, &TableProps::style, StyleKind::Table>},
    TableRule{"tblpPr", nullptr, false, true},
    TableRule{"tblOverlap"},
    TableRule{"bidiVisual", &readFlag<TableProps, &TableProps::rightToLeft>},
    TableRule{"tblStyleRowBandSize", &readCount<TableProps, &TableProps::rowBandSize, 0, 1000>},
    TableRule{"tblStyleColBandSize", &readCount<TableProps, &TableProps::columnBandSize, 0, 1000>},
    TableRule{"tblW", &readAnyWidth<TableProps, &TableProps::width>},
    TableRule{"jc", &readName<TableProps, Alignment, &TableProps::alignment, alignmentNames>},
    TableRule{"tblCellSpacing", &readWidth<TableProps, &TableProps::cellSpacing, 0>},
    TableRule{"tblInd", &readWidth<TableProps, &TableProps::indent, -longest>},
    TableRule{"tblBorders", &readInside<TableProps, &tableBorderRules>},
    TableRule{"shd", &readShading<TableProps, &TableProps::shading>},
    TableRule{"tblLayout", &readLayout},
    TableRule{"tblCellMar", &readInside<TableProps, &tableMarginRules>},
    TableRule{"tblLook", &readLook},
    TableRule{"tblCaption"},
    TableRule{"tblDescription"},
    TableRule{"tblPrChange"}};

constexpr std::array rulesOfTableBorders{TableRule{"top", tableBorder<&TableProps::borderTop>},
                                         TableRule{"start", tableBorder<&TableProps::borderStart>},
                                         TableRule{"left", tableBorder<&TableProps::borderStart>},
                                         TableRule{"bottom", tableBorder<&TableProps::borderBottom>},
                                         TableRule{"end", tableBorder<&TableProps::borderEnd>},
                                         TableRule{"right", tableBorder<&TableProps::borderEnd>},
                                         TableRule{"insideH", tableBorder<&TableProps::borderInsideH>},
                                         TableRule{"insideV", tableBorder<&TableProps::borderInsideV>}};

constexpr std::array rulesOfTableMargins{TableRule{"top", tableMargin<&TableProps::marginTop>},
                                         TableRule{"start", tableMargin<&TableProps::marginStart>},
                                         TableRule{"left", tableMargin<&TableProps::marginStart>},
                                         TableRule{"bottom", tableMargin<&TableProps::marginBottom>},
                                         TableRule{"end", tableMargin<&TableProps::marginEnd>},
                                         TableRule{"right", tableMargin<&TableProps::marginEnd>}};

constexpr std::uint32_t mostColumns = INT32_MAX; // the reader of the table refuses what is above the limit

constexpr std::array rulesOfRow{
    RowRule{"cnfStyle"},
    RowRule{"divId"},
    RowRule{"gridBefore", &readCount<RowProps, &RowProps::gridBefore, 0, mostColumns>},
    RowRule{"gridAfter", &readCount<RowProps, &RowProps::gridAfter, 0, mostColumns>},
    RowRule{"wBefore", &readAnyWidth<RowProps, &RowProps::widthBefore>},
    RowRule{"wAfter", &readAnyWidth<RowProps, &RowProps::widthAfter>},
    RowRule{"cantSplit", &readFlag<RowProps, &RowProps::cantSplit>},
    RowRule{"trHeight", &readHeight},
    RowRule{"tblHeader", &readFlag<RowProps, &RowProps::repeatAsHeader>},
    RowRule{"tblCellSpacing", nullptr, false, true},
    RowRule{"jc", &readName<RowProps, Alignment, &RowProps::alignment, alignmentNames>},
    RowRule{"hidden", nullptr, false, true},
    RowRule{"ins"},
    RowRule{"del"},
    RowRule{"trPrChange"}};

constexpr std::array rulesOfCell{
    CellRule{"cnfStyle"},
    CellRule{"tcW", &readAnyWidth<CellProps, &CellProps::width>},
    CellRule{"gridSpan", &readCount<CellProps, &CellProps::gridSpan, 0, mostColumns>},
    CellRule{"hMerge", &readHorizontalMerge},
    CellRule{"vMerge", &readVerticalMerge},
    CellRule{"tcBorders", &readInside<CellProps, &cellBorderRules>},
    CellRule{"shd", &readShading<CellProps, &CellProps::shading>},
    CellRule{"noWrap", &readFlag<CellProps, &CellProps::noWrap>},
    CellRule{"tcMar", &readInside<CellProps, &cellMarginRules>},
    CellRule{"textDirection", nullptr, false, true},
    CellRule{"tcFitText", nullptr, false, true},
    CellRule{"vAlign",
             &readName<CellProps, VerticalAlignment, &CellProps::verticalAlignment, verticalAlignmentNames>},
    CellRule{"hideMark"},
    CellRule{"headers"},
    CellRule{"cellIns"},
    CellRule{"cellDel"},
    CellRule{"cellMerge"},
    CellRule{"tcPrChange"}};

constexpr std::array rulesOfCellBorders{CellRule{"top", cellBorder<&CellProps::borderTop>},
                                        CellRule{"start", cellBorder<&CellProps::borderStart>},
                                        CellRule{"left", cellBorder<&CellProps::borderStart>},
                                        CellRule{"bottom", cellBorder<&CellProps::borderBottom>},
                                        CellRule{"end", cellBorder<&CellProps::borderEnd>},
                                        CellRule{"right", cellBorder<&CellProps::borderEnd>},
                                        CellRule{"insideH", cellBorder<&CellProps::borderInsideH>},
                                        CellRule{"insideV", cellBorder<&CellProps::borderInsideV>},
                                        CellRule{"tl2br", nullptr, false, true},
                                        CellRule{"tr2bl", nullptr, false, true}};

constexpr std::array rulesOfCellMargins{CellRule{"top", cellMargin<&CellProps::marginTop>},
                                        CellRule{"start", cellMargin<&CellProps::marginStart>},
                                        CellRule{"left", cellMargin<&CellProps::marginStart>},
                                        CellRule{"bottom", cellMargin<&CellProps::marginBottom>},
                                        CellRule{"end", cellMargin<&CellProps::marginEnd>},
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
