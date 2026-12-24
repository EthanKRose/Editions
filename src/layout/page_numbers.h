#pragma once

#include "core/model/properties.h"
#include "layout/derived_data.h"
#include "layout/leaves.h"

#include <cstdint>

namespace de {

// The fields of these leaves that show the number of their page get that as their value.
void addPageNumbers(DerivedData& derived, const Leaves& leaves, std::uint32_t number, NumberFormat format);
// Whether there is one.
bool showsPageNumber(const Leaves& leaves);

} // namespace de
