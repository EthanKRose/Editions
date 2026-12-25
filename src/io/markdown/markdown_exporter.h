#pragma once

#include "io/base/exporter.h"

namespace de {

// Writes Markdown (SPEC 8.5) in one normal form: reading that and writing it again gives the same bytes. The
// form in the context says how characters are written, and which pictures have an address. The report has
// everything else that the document has.
class MarkdownExporter : public Exporter {
public:
    Result<LossReport> write(const Document& document, const ExportContext& context, ByteSink& sink,
                             const CancelToken& cancel) override;
};

// Whether a file that MarkdownExporter made with this context has the text of the document (SPEC 8.7, step
// 3). Spaces do not count, and neither do pictures.
Result<void> verifyMarkdown(const Document& document, const ExportContext& context, ByteSource& file,
                            const CancelToken& cancel);

} // namespace de
