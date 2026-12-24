#pragma once

#include <cstddef>
#include <span>

// What the fuzz targets do with one input, and the normal tests with random changes of their fixtures. The
// input may be refused. If it is accepted, writing it and reading it again must give the same; otherwise they
// throw std::logic_error, which ends a fuzz target.
namespace fuzz {

void zip(std::span<const std::byte> file);        // a whole package
void description(std::span<const std::byte> xml); // [Content_Types].xml, a zero byte, and _rels/.rels
void xml(std::span<const std::byte> part);

} // namespace fuzz
