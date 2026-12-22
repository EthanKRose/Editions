#pragma once

#include "core/model/properties.h"

#include <cstdint>
#include <string>

namespace de {

// A number as a list, page or caption shows it, in English. Never longer than 100 units: a value that a
// format cannot write within that, and 0 in letters or Roman numerals, is written in digits. Bullet and None
// give nothing.
std::u16string numberText(std::uint32_t value, NumberFormat format);

} // namespace de
