#pragma once

#include "io/base/exporter.h"

namespace de {

// Writes plain text (SPEC 8.5) in the form that the context has: a line for each paragraph, and for each row
// of a table one with tabs between the cells. The report has everything else that the document has.
class TextExporter : public Exporter {
public:
    Result<LossReport> write(const Document& document, const ExportContext& context, ByteSink& sink,
                             const CancelToken& cancel) override;
};

// Whether a file that TextExporter made of the document with this context has its text (SPEC 8.7, step 3).
Result<void> verifyText(const Document& document, ByteSource& file, const CancelToken& cancel,
                        const ExportContext& context = {});

} // namespace de
