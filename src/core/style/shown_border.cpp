#include "core/style/shown_border.h"

#include <algorithm>
#include <cstdint>
#include <tuple>

namespace de {

namespace {

// The number of a style in the standard's list, of which only some are in the model.
int numberOf(BorderStyle style) {
    switch (style) {
    case BorderStyle::None:
        return 0;
    case BorderStyle::Single:
        return 1;
    case BorderStyle::Thick:
        return 2;
    case BorderStyle::Double:
        return 3;
    case BorderStyle::Dotted:
        return 4;
    case BorderStyle::Dashed:
        return 5;
    case BorderStyle::DotDash:
        return 6;
    case BorderStyle::DotDotDash:
        return 7;
    case BorderStyle::Triple:
        return 8;
    case BorderStyle::Wave:
        return 18;
    }
    return 0;
}

// Larger is stronger. Of colors, the standard compares these three sums, the smaller one first.
auto strengthOf(const Border& border) {
    const std::uint32_t rgb = border.color.automatic ? 0 : border.color.rgb;
    const int red = static_cast<int>(rgb >> 16U & 0xFFU), green = static_cast<int>(rgb >> 8U & 0xFFU),
              blue = static_cast<int>(rgb & 0xFFU);
    const int number = numberOf(border.style);
    return std::tuple(number * lineCount(border), -number, lineWidth(border), -(red + blue + 2 * green),
                      -(blue + 2 * green), -green);
}

// Whether the first beats the second, if both are of cells or both of the table.
bool isStronger(const Border& first, const Border& second) { return strengthOf(first) > strengthOf(second); }

BorderSide sideOf(const std::optional<Border>& ofCell, const std::optional<Border>& ofTable) {
    return ofCell ? BorderSide{*ofCell, true} : BorderSide{ofTable.value_or(Border()), false};
}

} // namespace

Emu lineWidth(const Border& border) {
    return border.style == BorderStyle::None
               ? 0
               : static_cast<Emu>(std::clamp<std::uint32_t>(border.eighthPoints, 2, 96)) * emuPerPoint / 8;
}

int lineCount(const Border& border) {
    switch (border.style) {
    case BorderStyle::None:
        return 0;
    case BorderStyle::Double:
        return 2;
    case BorderStyle::Triple:
        return 3;
    default:
        return 1;
    }
}

BorderSide sideAcross(const TableProps& table, const CellProps& look, bool isTop, bool isOuter) {
    const std::optional<Border>& own = isTop ? look.borderTop : look.borderBottom;
    if (isOuter)
        return sideOf(own, isTop ? table.borderTop : table.borderBottom);
    return sideOf(own ? own : look.borderInsideH, table.borderInsideH);
}

BorderSide sideDown(const TableProps& table, const CellProps& direct, const CellProps& look, bool isStart,
                    bool isOuter) {
    const auto edge = isStart ? &CellProps::borderStart : &CellProps::borderEnd;
    if (isOuter)
        return sideOf(look.*edge, isStart ? table.borderStart : table.borderEnd);
    const bool isInside = !(direct.*edge) && look.borderInsideV;
    return sideOf(isInside ? look.borderInsideV : look.*edge, table.borderInsideV);
}

Border shownBorder(const BorderSide& first, const BorderSide& second) {
    const Border& winner = first.isOfCell != second.isOfCell
                               ? (first.isOfCell ? first : second).border
                               : (isStronger(second.border, first.border) ? second : first).border;
    return winner.style == BorderStyle::None ? Border() : winner;
}

} // namespace de
