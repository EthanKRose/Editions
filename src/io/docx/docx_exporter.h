#pragma once

#include "io/base/exporter.h"
#include "io/base/limits.h"

namespace de {

// Writes .docx files (SPEC 8.2 to 8.4). A document that was opened from one keeps all of it that nobody
// changed. The same document and context give the same bytes on one computer.
class DocxExporter : public Exporter {
public:
    // Refuses to write what the importer with these limits would refuse to open.
    explicit DocxExporter(const Limits& limits = {}) : limits_(limits) {}

    // The report has what the file cannot say, and what had to go.
    Result<LossReport> write(const Document& document, const ExportContext& context, ByteSink& sink,
                             const CancelToken& cancel) override;

private:
    Limits limits_;
};

} // namespace de
