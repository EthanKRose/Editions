#pragma once

#include "core/model/document.h"
#include "core/model/properties.h"
#include "layout/derived_data.h"
#include "layout/flow_cache.h"
#include "layout/layout_state.h"
#include "layout/leaves.h"

#include <cstdint>

namespace de {

// The fields Page, NumPages and PageRef (docs/SPEC.md 4.6, 7.8). Their values are a part of the layout, never
// of the document.
//
// - Page and PageRef take the number format of the section of the page they mean, NumPages counts all pages.
//   A number format in the instruction comes before that. PageRef takes \h, a link.
// - A reference to a bookmark that is not there has no target. Without a value, and so with their saved
//   result, are locked and deleted fields, those with another switch, and references into other stories than
//   the body.

// All of them that these pages of a complete layout give.
DerivedData::PageValues pageValuesOf(const LayoutState& state, FlowCache& cache);

// What the next version of a document is laid out with first: the derived data of that, with the page
// numbers that its fields had in the version before. If that is empty, they show their saved results.
DerivedData nextDerivedData(const Document& document, const LayoutState& before);

// Gives all of them an extra width, which is 0 if they had none. Those whose text is not that of `state` any
// more get what they need to be as wide as they are there. `isExact`: also if the new text is wider.
void keepWidths(const LayoutState& state, DerivedData& derived, FlowCache& cache, bool isExact);

// The Page fields of a header get this value.
void addPageNumbers(DerivedData& derived, const Leaves& leaves, std::uint32_t number, NumberFormat format);
// Whether there is one.
bool showsPageNumber(const Leaves& leaves);

} // namespace de
