#pragma once

#include "core/base/units.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace de {

// Where the cells of a table are in its grid, and how wide its columns are. For the commands, and for layout.

// The columns of a cell. 64 bits, so that no span can overflow a sum.
struct Place {
    std::uint64_t column = 0, span = 1;

    std::uint64_t end() const { return column + span; }
    auto operator<=>(const Place&) const = default;
};

// One per cell, from left to right.
std::vector<Place> placesOf(const Row& row);

inline bool continues(const Cell& cell) { return cell.props->verticalMerge == VerticalMerge::Continue; }

// Whether there is nothing in the cell but paragraphs without text.
bool hasNoText(const Cell& cell);

// The rows that a cell covers with those merged with it, from the first up to, not including, the end. The
// table keeps rule 5 of SPEC 4.3.
std::pair<std::size_t, std::size_t> mergedRows(const std::vector<Ref<Row>>& rows, std::size_t row,
                                               std::size_t cell);

// More than any page, and the sum of all columns of a table is still exact in a double.
inline constexpr Emu maxSaneWidth = 274'877'906'944; // 2 to the power of 38

// The widest that a file can say of a table, a column or a cell: 22 inches, as wide as a page can be, or 600
// percent. No command writes more.
inline constexpr Emu widestLength = fromPoints(1584);
inline constexpr std::int64_t widestPercent = 30'000;

// The widths of the columns of a grid, for computing in proportion.
class ColumnWidths {
public:
    // Whatever a file says, these are sane, and if no column has a width, all count as equal.
    explicit ColumnWidths(const std::vector<Emu>& grid);
    // Of widths that come from all() or scaledTo(), and count as they are. They may add up to nothing.
    static ColumnWidths exactly(const std::vector<Emu>& widths);

    // Whether some column of the grid has a width.
    bool isUsable() const { return isUsable_; }
    std::size_t size() const { return edges_.size() - 1; }
    Emu total() const { return edges_.back(); }
    // Of the columns from the first one up to the end, which lie in the grid.
    Emu of(std::uint64_t first, std::uint64_t end) const;
    // One by one.
    std::vector<Emu> all() const;

private:
    ColumnWidths() = default;

    std::vector<Emu> edges_{0}; // where each column starts, and the last one ends
    bool isUsable_ = false;
};

// The widths in proportion, so that they add up to exactly this. Each edge between two columns is rounded, so
// no error adds up. The widths are sane, and some are not 0.
std::vector<Emu> scaledTo(const std::vector<Emu>& widths, Emu total);

// `total` in equal parts, which differ by one unit at most. None is empty if there are as many units.
std::vector<Emu> equalParts(Emu total, std::size_t count);

// The width in proportion, when what it is about was `old` wide and is now `now`. One that is no length or
// percentage stays as it is, as does one over nothing. None is wider than a file can say.
std::optional<TableWidth> inProportion(const std::optional<TableWidth>& width, Emu old, Emu now);

// What one row says about the width of a cell, or of its empty columns.
struct WidthOver {
    std::optional<TableWidth> width;
    Emu old = 0, now = 0; // of the columns under it, before and after a change of the grid; 0: not there
    bool isNew = false;   // `width` is that of another cell, over columns of the width `old`
};
// The widths after the change, one for each. One that is that of its columns stays so. Percentages are of the
// table, which has these widths; those of a row that covers all of the table add up to what they did before.
std::vector<std::optional<TableWidth>> scaledRow(const std::vector<WidthOver>& row, Emu oldTable,
                                                 Emu newTable);

} // namespace de
