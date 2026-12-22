#pragma once

#include "core/model/document.h"

#include <cstdint>

namespace de {

enum class PageSize : std::uint8_t { A4, Letter };

// A new, empty document with the built-in styles (SPEC 4.4). The caller picks the page size by locale and
// owns the result.
Document defaultDocument(PageSize size);

} // namespace de
