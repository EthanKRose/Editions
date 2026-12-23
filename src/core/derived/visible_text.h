#pragma once

#include "core/model/inline.h"
#include "core/model/nodes.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace de {

// Internal to src/core: what a reader sees of some text. Tracked deleted text does not count, nor do field
// markers and pictures, notes, breaks and opaque objects.

// Its saved result. Fields in it, too, show theirs, as deep as DocumentLimits::fieldNesting.
std::u16string savedText(const Field& field);

// What a field at this offset shows.
using ShownField = std::function<std::u16string(std::uint32_t offset, const Field& field)>;
// Appends what is seen of [from, to) of the paragraph, in time in proportion to that. `firstObject` is the
// index of the first object that is not before `from`.
void appendVisible(std::u16string& result, const Paragraph& paragraph, std::uint32_t from, std::uint32_t to,
                   std::size_t firstObject, const ShownField& shown);

} // namespace de
