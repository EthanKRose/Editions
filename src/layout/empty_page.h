#pragma once

#include "core/model/properties.h"
#include "layout/layout_state.h"

namespace de {

// The page of a section, before anything is on it. A size that makes no sense is that of Word, and margins
// that leave no room are none.
PageLayout emptyPage(const SectionProps& section);

} // namespace de
