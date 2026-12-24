#pragma once

#include "io/base/importer.h"

namespace de {

// Reads .docx and .dotx files (SPEC 8.2 to 8.4). Any file gives a valid document or an error.
class DocxImporter : public Importer {
public:
    Result<ImportResult> read(ByteSource& source, const Limits& limits, const CancelToken& cancel) override;
};

} // namespace de
