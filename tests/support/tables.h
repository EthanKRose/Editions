#pragma once

#include "layout/page_builder.h"
#include "layout/table_flow.h"
#include "support/fake_shaper.h"
#include "support/pages.h"

#include <cstddef>
#include <initializer_list>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// Tables on pages whose places are easy to work out: without margins and borders, and with fixed columns.
// The pages are those of support/pages.h, a body of 100 by 50 points at 10, 10.
namespace de::test {

inline TableProps bare() {
    TableProps props;
    props.fixedLayout = true;
    props.marginTop = props.marginBottom = props.marginStart = props.marginEnd = 0;
    return props;
}

template <class... Rows> Table tableOf(TableProps props, std::initializer_list<double> widths, Rows... rows) {
    Table result = table(std::move(rows)...);
    result.props = ref(std::move(props));
    result.grid.clear();
    for (const double width : widths)
        result.grid.push_back(pt(width));
    return result;
}
template <class... Rows> Table fixedTable(std::initializer_list<double> widths, Rows... rows) {
    return tableOf(bare(), widths, std::move(rows)...);
}

inline Cell with(CellProps props, Cell cell) {
    cell.props = ref(std::move(props));
    return cell;
}
inline Row with(RowProps props, Row row) {
    row.props = ref(std::move(props));
    return row;
}
inline RowProps headerRow() { return only(&RowProps::repeatAsHeader, true); }
inline RowProps wholeRow() { return only(&RowProps::cantSplit, true); }
inline RowProps rowHeight(double height, HeightRule rule = HeightRule::AtLeast) {
    RowProps props = only(&RowProps::height, pt(height));
    props.heightRule = rule;
    return props;
}
// A border of this width in points.
inline Border thick(double width, BorderStyle style = BorderStyle::Single, std::uint32_t rgb = 0) {
    return {style, static_cast<std::uint32_t>(width * 8), 0, {rgb == 0, rgb}};
}
inline TableProps ruled(double width = 2, TableProps props = bare()) {
    props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = props.borderInsideH =
        props.borderInsideV = thick(width);
    return props;
}

inline LayoutState laidOut(const Document& document) {
    FakeShaper shaper;
    return layoutAll(document, computeDerivedData(document), shaper);
}

namespace shown {

inline double left(Emu x) { return toPoints(x) - 10; }

// The first letter of each line, with its place in the body: "a 0,0  b 20,10". A repeated header has a star.
inline std::string lines(const PageLayout& page) {
    std::ostringstream out;
    for (const PlacedFragment& item : page.items)
        for (const PlacedLine& line : item.fragment->lines) {
            out << (out.tellp() > 0 ? "  " : "");
            const InlineContent* content = item.fragment->content.get();
            out << (content && line.line->begin < content->text.size()
                        ? static_cast<char>(content->text[line.line->begin])
                        : '.')
                << (item.isRepeated ? "*" : "") << ' ' << left(item.origin.x) << ','
                << left(item.origin.y + line.y);
        }
    return out.str();
}
// The places of the cells: "0,0 20x10  20,0 20x10".
inline std::string cells(const PageLayout& page) {
    std::ostringstream out;
    for (const CellBox& cell : page.cells)
        out << (out.tellp() > 0 ? "  " : "") << left(cell.rect.x) << ',' << left(cell.rect.y) << ' '
            << toPoints(cell.rect.width) << 'x' << toPoints(cell.rect.height);
    return out.str();
}
// The borders, those across first: "0,0 40x2  0,0 2x10".
inline std::string borders(const PageLayout& page) {
    std::ostringstream out;
    for (const bool isAcross : {true, false})
        for (const TableLine& line : page.lines)
            if (line.isAcross == isAcross)
                out << (out.tellp() > 0 ? "  " : "") << left(line.rect.x) << ',' << left(line.rect.y) << ' '
                    << toPoints(line.rect.width) << 'x' << toPoints(line.rect.height);
    return out.str();
}

} // namespace shown

// What is on each page.
inline std::vector<std::string> linesOn(const LayoutState& state) {
    std::vector<std::string> result;
    result.reserve(state.pages.size());
    for (const Ref<PageLayout>& page : state.pages)
        result.push_back(shown::lines(*page));
    return result;
}

} // namespace de::test
