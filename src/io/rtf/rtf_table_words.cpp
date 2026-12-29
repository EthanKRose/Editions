#include "io/rtf/rtf_words.h"

#include "io/rtf/rtf_names.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace de {

using namespace rtf;

namespace {

template <unsigned index> void rowBorder(R& r, N /*n*/) {
    r.edges = R::Edges::Row;
    r.border = 1U << index;
    r.row.borders[index] = {};
    r.row.hasBorder[index] = true;
}
template <unsigned index> void cellBorder(R& r, N /*n*/) {
    r.edges = R::Edges::Cell;
    r.border = 1U << index;
    r.row.next.borders[index] = {};
    r.row.next.hasBorder[index] = true;
}
void diagonal(R& r, N /*n*/) { r.edges = R::Edges::None; }

void startRow(R& r, N /*n*/) { r.row = {}; }
void endCellFormat(R& r, N n) {
    const std::size_t most = r.limits().document.tableColumns;
    if (r.row.cells.size() == most)
        throw RtfStopped{tooMany("columns of a table", most)};
    // Columns that are written behind the farthest edge, each as narrow as can be, have to stay apart.
    const int edge = n.value_or(0);
    const int last = mostEdge + static_cast<int>(most) * rtfNarrowestCell;
    r.row.next.end = r.inRange(edge, -mostEdge, edge <= last ? last : mostEdge);
    r.row.cells.push_back(std::exchange(r.row.next, {}));
}
void nestedCell(R& r, N /*n*/) {
    r.tell(LossSeverity::Approximated, LossCode::NotInFormat, u"tables in tables, which become lines");
    r.addText(u"\t");
}
template <int RtfRowLook::* value, int least, int most> void rowNumber(R& r, N n) {
    r.row.*value = r.inRange(n.value_or(0), least, most);
}
template <bool RtfRowLook::* value> void rowFlag(R& r, N n) { r.row.*value = n.value_or(1) != 0; }
template <Alignment value> void alignRow(R& r, N /*n*/) { r.row.alignment = value; }
template <std::size_t side> void rowMargin(R& r, N n) {
    r.row.margins[side] = r.inRange(n.value_or(0), 0, mostTwips);
}
template <std::size_t side> void cellMargin(R& r, N n) {
    r.row.next.margins[side] = r.inRange(n.value_or(0), 0, mostTwips);
}
template <int RtfCellFormat::* value, int least, int most> void cellNumber(R& r, N n) {
    r.row.next.*value = r.inRange(n.value_or(0), least, most);
}
template <bool RtfCellFormat::* value> void cellFlag(R& r, N /*n*/) { r.row.next.*value = true; }
template <VerticalAlignment value> void alignCell(R& r, N /*n*/) { r.row.next.vertical = value; }
template <int RtfShade::* value, int most> void shadeCell(R& r, N n) {
    r.row.next.shade.*value = std::clamp(n.value_or(0), 0, most);
}

} // namespace

void addTableWords(RtfWords& words) {
    words.insert({
        {"trowd", startRow},
        {"row", [](R& r, N /*n*/) { r.endRow(); }},
        {"cell", [](R& r, N /*n*/) { r.endCell(); }},
        {"cellx", endCellFormat},
        {"nestcell", nestedCell},
        {"intbl", [](R& r, N /*n*/) { r.paragraph().isInTable = true; }},
        {"itap",
         [](R& r, N n) {
             if (n.value_or(1) <= 0)
                 r.paragraph().isInTable = false;
         }},
        {"trleft", rowNumber<&RtfRowLook::left, -mostTwips, mostTwips>},
        {"trgaph", rowNumber<&RtfRowLook::gap, 0, mostTwips>},
        {"trrh", rowNumber<&RtfRowLook::height, -mostTwips, mostTwips>},
        {"trftsWidth", rowNumber<&RtfRowLook::widthKind, 0, 3>},
        {"trwWidth", rowNumber<&RtfRowLook::width, 0, mostTwips>},
        {"trhdr", rowFlag<&RtfRowLook::isHeader>},
        {"trkeep", rowFlag<&RtfRowLook::isKept>},
        {"trautofit", rowFlag<&RtfRowLook::fitsContent>},
        {"rtlrow", rowFlag<&RtfRowLook::isRightToLeft>},
        {"trql", alignRow<Alignment::Start>},
        {"trqc", alignRow<Alignment::Center>},
        {"trqr", alignRow<Alignment::End>},
        {"trpaddt", rowMargin<0>},
        {"trpaddb", rowMargin<1>},
        {"trpaddl", rowMargin<2>},
        {"trpaddr", rowMargin<3>},
        {"trbrdrt", rowBorder<0>},
        {"trbrdrb", rowBorder<1>},
        {"trbrdrl", rowBorder<2>},
        {"trbrdrr", rowBorder<3>},
        {"trbrdrh", rowBorder<4>},
        {"trbrdrv", rowBorder<5>},
        {"clbrdrt", cellBorder<0>},
        {"clbrdrb", cellBorder<1>},
        {"clbrdrl", cellBorder<2>},
        {"clbrdrr", cellBorder<3>},
        {"cldglu", diagonal},
        {"cldgll", diagonal},
        {"clpadt", cellMargin<0>},
        {"clpadb", cellMargin<1>},
        {"clpadl", cellMargin<2>},
        {"clpadr", cellMargin<3>},
        {"clftsWidth", cellNumber<&RtfCellFormat::widthKind, 0, 3>},
        {"clwWidth", cellNumber<&RtfCellFormat::width, 0, mostTwips>},
        {"clvmgf", cellFlag<&RtfCellFormat::startsRows>},
        {"clvmrg", cellFlag<&RtfCellFormat::continuesRows>},
        {"clmrg", cellFlag<&RtfCellFormat::continuesColumns>},
        {"clNoWrap", cellFlag<&RtfCellFormat::noWrap>},
        {"clvertalt", alignCell<VerticalAlignment::Top>},
        {"clvertalc", alignCell<VerticalAlignment::Center>},
        {"clvertalb", alignCell<VerticalAlignment::Bottom>},
        {"clcbpat", shadeCell<&RtfShade::fill, mostStart>},
        {"clcfpat", shadeCell<&RtfShade::color, mostStart>},
        {"clshdng", shadeCell<&RtfShade::percent, 10000>},
    });
}

} // namespace de
