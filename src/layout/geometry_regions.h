#pragma once

#include "layout/geometry.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace de {

// A page as regions with lines and cells in them: each column of the body, whose number is noCell, and each
// cell, which is a region too. Repeated headers of tables are left out, and so are the header and footer of
// the page. For one question; the state must outlive it.
class Geometry::Regions {
public:
    Regions(const LayoutState& state, std::size_t page);

    // Something in a region: a line with text, or a cell.
    struct Piece {
        Emu top = 0, bottom = 0;
        LineAt line;
        std::uint32_t cell = noCell; // not noCell: it is this cell, and has no line
    };

    // At least one.
    std::size_t columns() const { return std::max<std::size_t>(page_.columns.size(), 1); }
    // The column closest to the point: of the closest band.
    std::size_t columnAt(Point point) const;
    // The line of the column closest to the point: that in the cell it is in, if there is one.
    std::optional<LineAt> closest(std::size_t column, Point point) const;
    // The next piece of the region below or above `from`, or its first or last one. Of those beside one
    // another the closest to `x`.
    std::optional<Piece> beyond(std::size_t column, std::uint32_t region, std::optional<Emu> from,
                                bool isDown, Emu x) const;

private:
    std::vector<Piece> piecesOf(std::size_t column, std::uint32_t region) const;
    Emu sideways(const Piece& piece, Emu x) const; // how far it is away

    const PageLayout& page_;
    std::size_t index_;
    std::vector<bool> hasText_; // of each cell, also in the tables in it
};

// Takes something of a page into another one, as a part of its body. `firstCell`: the cell that becomes the
// first one there.
inline void takeFragment(PageLayout& to, PlacedFragment item, std::uint32_t firstCell) {
    item.region = RegionKind::Body;
    item.cell = item.cell == noCell ? noCell : item.cell - firstCell;
    to.items.push_back(std::move(item));
}
inline void takeCell(PageLayout& to, CellBox cell, std::uint32_t firstCell) {
    cell.region = RegionKind::Body;
    cell.around = cell.around == noCell ? noCell : cell.around - firstCell;
    to.cells.push_back(cell);
}

} // namespace de
