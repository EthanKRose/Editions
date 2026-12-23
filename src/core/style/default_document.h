#pragma once

#include "core/base/units.h"
#include "core/model/document.h"
#include "core/style/stylesheet.h"

#include <cstdint>

namespace de {

enum class PageSize : std::uint8_t { A4, Letter };

// A new, empty document with the built-in styles (SPEC 4.4). The caller picks the page size by locale and
// owns the result.
Document defaultDocument(PageSize size);

// The built-in style of entries of a contents list, `toc 1` to `toc 9`, for lines of this width. A new
// document has the first three. The caller owns the result.
Style contentsStyle(std::uint32_t level, Emu textWidth);

} // namespace de
