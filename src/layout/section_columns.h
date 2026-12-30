#pragma once

#include "core/base/units.h"
#include "core/model/properties.h"

#include <cstddef>
#include <vector>

namespace de {

// Where a column of a section stands, from the left edge of the page.
struct ColumnSpan {
    Emu x = 0, width = 0;
    bool operator==(const ColumnSpan&) const = default;
};

inline constexpr std::size_t mostColumns = 45; // as Word allows

// The columns of a section, whatever a file says of them: at least one, and at most `mostColumns`.
// Each has a width and begins on the page.
//
// - Those of given widths count if there are two with a width; else there is one, the whole body. If they
//   would reach out of the page, all lengths shrink alike until they fit between the margins.
// - Columns that are as wide as each other share what their distances leave. If that is nothing, there is
// one.
std::vector<ColumnSpan> columnsOf(const SectionProps& section);

// Whether a paragraph that goes on in the next one of these columns can find another width there.
bool haveOtherWidths(const std::vector<ColumnSpan>& columns);
Emu narrowest(const std::vector<ColumnSpan>& columns);

} // namespace de
