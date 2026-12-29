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

// The parts of a .docx file in `docxParts` (seeds.h), with a zero byte between them. If the importer accepts
// it, the document keeps the rules of the model and can be saved, also without the first half of its body.
void docx(std::span<const std::byte> parts);

// Files. What a document that was read is written as stays the same when it is read and written again.
void text(std::span<const std::byte> file);
void markdown(std::span<const std::byte> file);
void rtf(std::span<const std::byte> file);

} // namespace fuzz
