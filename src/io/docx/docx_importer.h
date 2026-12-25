#pragma once

#include "io/base/importer.h"

#include <string_view>

namespace de {

// The message of the error for a file from which the importer made a document that breaks the rules of the
// model: a mistake of ours, which random tests look for.
inline constexpr std::string_view invalidDocument = "the document cannot be read";

// Reads .docx and .dotx files (SPEC 8.2 to 8.4). Any file gives a valid document or an error.
class DocxImporter : public Importer {
public:
    Result<ImportResult> read(ByteSource& source, const Limits& limits, const CancelToken& cancel) override;
};

// Internal to the .docx exporter: the fonts of the theme of a package that was read, as the importer had
// them.
struct ThemeFonts;
ThemeFonts themeOf(const OpcPackage& package, const CancelToken& cancel);

} // namespace de
