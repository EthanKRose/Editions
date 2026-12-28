#pragma once

#include "core/commands/table_grid.h"
#include "io/base/shown_text.h"
#include "io/rtf/rtf_look_writer.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace de {

// Internal to the RTF writer. Writes what comes in front of the content of each row of a table. The table,
// the document and the writer of looks must outlive it. Tells what is lost.
class RtfTableWriter {
public:
    RtfTableWriter(const Table& table, ShownDocument& shown, RtfLookWriter& looks);

    std::string row(std::size_t index);

private:
    enum class Side : std::uint8_t { Top, Bottom, Start, End };
    // Of the cells next to each other, all that the borders need.
    struct Line {
        std::vector<Place> places;
        std::vector<CellProps> looks;
    };

    Line lineOf(std::size_t index);
    Border borderOf(std::size_t cell, Side side) const;
    std::string cell(std::size_t index, const Cell& cell);
    int edge(std::uint64_t column) const; // in twips

    const Table& table_;
    ShownDocument& shown_;
    RtfLookWriter& looks_;
    TableProps look_;
    std::vector<int> edges_; // of the columns, without the indent
    int indent_ = 0;
    std::optional<std::size_t> lineAt_; // the row that `line_` is
    Line above_, line_, below_;
};

} // namespace de
