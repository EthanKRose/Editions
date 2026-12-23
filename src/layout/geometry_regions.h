#pragma once

#include "layout/geometry.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace de {

// A page as regions with lines and cells in them: the body, whose number is noCell, and each cell, which is a
// region too. Repeated headers are left out. For one question; the state must outlive it.
class Geometry::Regions {
public:
    Regions(const LayoutState& state, std::size_t page);

    // Something in a region: a line with text, or a cell.
    struct Piece {
        Emu top = 0, bottom = 0;
        LineAt line;
        std::uint32_t cell = noCell; // not noCell: it is this cell, and has no line
    };

    // The line closest to the point: that in the cell it is in, if there is one.
    std::optional<LineAt> closest(Point point) const;
    // The next piece of the region below or above `from`, or its first or last one. Of those beside one
    // another the closest to `x`.
    std::optional<Piece> beyond(std::uint32_t region, std::optional<Emu> from, bool isDown, Emu x) const;
    // Where the cell of another page goes on here.
    std::optional<std::uint32_t> same(const CellBox& cell) const;

private:
    std::vector<Piece> piecesOf(std::uint32_t region) const;
    Emu sideways(const Piece& piece, Emu x) const; // how far it is away

    const PageLayout& page_;
    std::size_t index_;
    std::vector<bool> hasText_; // of each cell, also in the tables in it
};

} // namespace de
