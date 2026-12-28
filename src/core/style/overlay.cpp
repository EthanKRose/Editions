#include "core/style/overlay.h"

#include <cstddef>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

namespace de {

namespace {

// The bindings name all members, so a new one that is not listed here does not compile.
template <class P> auto runMembers(P& v) {
    auto& [style, fontAscii, fontHighAnsi, fontEastAsia, fontComplex, symbolFont, size, sizeComplex, bold,
           boldComplex, italic, italicComplex, caps, smallCaps, strike, doubleStrike, hidden, underline,
           color, highlight, shading, verticalPosition, raise, letterSpacing, kerningFrom, scalePercent,
           rightToLeft, language, languageEastAsia, languageComplex, noSpellCheck, unknown] = v;
    return std::tie(style, fontAscii, fontHighAnsi, fontEastAsia, fontComplex, symbolFont, size, sizeComplex,
                    bold, boldComplex, italic, italicComplex, caps, smallCaps, strike, doubleStrike, hidden,
                    underline, color, highlight, shading, verticalPosition, raise, letterSpacing, kerningFrom,
                    scalePercent, rightToLeft, language, languageEastAsia, languageComplex, noSpellCheck);
}

template <class P> auto paragraphMembers(P& v) {
    auto& [style, alignment, indentStart, indentEnd, indentFirstLine, spaceBefore, spaceAfter,
           spaceBeforeAuto, spaceAfterAuto, contextualSpacing, lineSpacing, keepWithNext, keepLinesTogether,
           pageBreakBefore, widowControl, tabs, numbering, numberingLevel, outlineLevel, borderTop,
           borderBottom, borderStart, borderEnd, borderBetween, shading, rightToLeft, unknown] = v;
    return std::tie(style, alignment, indentStart, indentEnd, indentFirstLine, spaceBefore, spaceAfter,
                    spaceBeforeAuto, spaceAfterAuto, contextualSpacing, lineSpacing, keepWithNext,
                    keepLinesTogether, pageBreakBefore, widowControl, numbering, numberingLevel, outlineLevel,
                    borderTop, borderBottom, borderStart, borderEnd, borderBetween, shading, rightToLeft);
}

template <class P> auto tableMembers(P& v) {
    auto& [style, width, alignment, indent, fixedLayout, borderTop, borderBottom, borderStart, borderEnd,
           borderInsideH, borderInsideV, marginTop, marginBottom, marginStart, marginEnd, cellSpacing,
           shading, look, rowBandSize, columnBandSize, rightToLeft, unknown] = v;
    return std::tie(style, width, alignment, indent, fixedLayout, borderTop, borderBottom, borderStart,
                    borderEnd, borderInsideH, borderInsideV, marginTop, marginBottom, marginStart, marginEnd,
                    cellSpacing, shading, look, rowBandSize, columnBandSize, rightToLeft);
}

template <class P> auto rowMembers(P& v) {
    auto& [gridBefore, gridAfter, widthBefore, widthAfter, height, heightRule, cantSplit, repeatAsHeader,
           alignment, unknown] = v;
    return std::tie(gridBefore, gridAfter, widthBefore, widthAfter, height, heightRule, cantSplit,
                    repeatAsHeader, alignment);
}

template <class P> auto cellMembers(P& v) {
    auto& [gridSpan, verticalMerge, width, borderTop, borderBottom, borderStart, borderEnd, borderInsideH,
           borderInsideV, marginTop, marginBottom, marginStart, marginEnd, shading, verticalAlignment, noWrap,
           unknown] = v;
    return std::tie(gridSpan, verticalMerge, width, borderTop, borderBottom, borderStart, borderEnd,
                    borderInsideH, borderInsideV, marginTop, marginBottom, marginStart, marginEnd, shading,
                    verticalAlignment, noWrap);
}

template <class Into, class From> void take(Into into, From from) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        ((std::get<I>(from) ? void(std::get<I>(into) = std::get<I>(from)) : void()), ...);
    }(std::make_index_sequence<std::tuple_size_v<Into>>{});
}

template <class Into, class From> void keep(Into base, From other) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        ((std::get<I>(base) == std::get<I>(other) ? void() : std::get<I>(base).reset()), ...);
    }(std::make_index_sequence<std::tuple_size_v<Into>>{});
}

template <class Into, class From> void drop(Into base, From other) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        ((std::get<I>(base) == std::get<I>(other) ? std::get<I>(base).reset() : void()), ...);
    }(std::make_index_sequence<std::tuple_size_v<Into>>{});
}

void mergeTabs(std::optional<std::vector<TabStop>>& base, const std::optional<std::vector<TabStop>>& top) {
    if (!top)
        return;
    std::vector<TabStop> merged = withTabStops(base.value_or(std::vector<TabStop>{}), *top);
    std::erase_if(merged, [](const TabStop& stop) { return stop.kind == TabKind::Clear; });
    base = std::move(merged);
}

} // namespace

std::vector<TabStop> withTabStops(const std::vector<TabStop>& stops, const std::vector<TabStop>& others) {
    std::map<Emu, TabStop> byPosition;
    for (const std::vector<TabStop>* each : {&stops, &others})
        for (const TabStop& stop : *each)
            byPosition[stop.position] = stop;
    std::vector<TabStop> result;
    result.reserve(byPosition.size());
    for (const auto& [position, stop] : byPosition)
        result.push_back(stop);
    return result;
}

void overlay(RunProps& base, const RunProps& top) { take(runMembers(base), runMembers(top)); }

void overlay(ParagraphProps& base, const ParagraphProps& top) {
    take(paragraphMembers(base), paragraphMembers(top));
    mergeTabs(base.tabs, top.tabs);
}

void overlay(TableProps& base, const TableProps& top) { take(tableMembers(base), tableMembers(top)); }
void overlay(RowProps& base, const RowProps& top) { take(rowMembers(base), rowMembers(top)); }
void overlay(CellProps& base, const CellProps& top) { take(cellMembers(base), cellMembers(top)); }

void keepCommon(RunProps& base, const RunProps& other) { keep(runMembers(base), runMembers(other)); }
void keepDifferent(RunProps& base, const RunProps& other) { drop(runMembers(base), runMembers(other)); }
void keepCommon(ParagraphProps& base, const ParagraphProps& other) {
    keep(paragraphMembers(base), paragraphMembers(other));
    if (base.tabs != other.tabs)
        base.tabs.reset();
}
void keepCommon(RowProps& base, const RowProps& other) { keep(rowMembers(base), rowMembers(other)); }
void keepCommon(CellProps& base, const CellProps& other) { keep(cellMembers(base), cellMembers(other)); }
void keepCommon(SectionProps& base, const SectionProps& other) {
    const auto members = [](auto& props) {
        return std::tie(props.start, props.pageWidth, props.pageHeight, props.landscape, props.marginTop,
                        props.marginBottom, props.marginLeft, props.marginRight, props.marginHeader,
                        props.marginFooter, props.gutter, props.columnCount, props.columnSpacing,
                        props.columnSeparator, props.unequalColumns, props.differentFirstPage,
                        props.pageNumberFormat, props.pageNumberStart);
    };
    keep(members(base), members(other));
}

} // namespace de
