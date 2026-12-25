#pragma once

#include "core/base/result.h"
#include "io/base/byte_stream.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace de {

enum class FileFormat : std::uint8_t { Docx, Rtf, Markdown, Text };

// By the extension of a name, in any case and without the period. Empty for any that is not of ours.
std::optional<FileFormat> formatOfExtension(std::string_view extension);

// Which importer a file is for: by its content first, then by the extension of its name, in any case and
// without the period. Every ZIP file and every file of old Office is for the .docx importer, which says what
// is wrong with it. Empty if neither tells. Fails only if the source does.
Result<std::optional<FileFormat>> recognizeFormat(ByteSource& source, std::string_view extension);

} // namespace de
