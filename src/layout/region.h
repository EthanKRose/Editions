#pragma once

#include "core/base/units.h"

#include <algorithm>

namespace de {

// The largest length that layout takes from a document, the widest page of Word. Files can say anything; with
// this limit, no sum over a document gets near the end of Emu.
inline constexpr Emu maxLength = fromPoints(1584);
constexpr Emu limited(Emu length, Emu least = 0) { return std::clamp(length, least, maxLength); }

} // namespace de
