#pragma once

#include "core/commands/slice.h"
#include "io/base/exporter.h"

#include <string>

namespace de {

// Writes RTF (SPEC 8.5), in ASCII only and in one normal form: the same document gives the same bytes. The
// report has what the document has besides.
class RtfExporter : public Exporter {
public:
    Result<LossReport> write(const Document& document, const ExportContext& context, ByteSink& sink,
                             const CancelToken& cancel) override;
};

// Whether a file that RtfExporter made with this context has the text of the document (SPEC 8.7, step 3), and
// as many pictures.
Result<void> verifyRtf(const Document& document, ByteSource& file, const CancelToken& cancel,
                       const ExportContext& context = {});

// The slice as RTF for other programs, with nothing of its document that it does not show: only the styles,
// lists, fonts and colors that it uses, and no hidden text. May throw std::bad_alloc.
std::string rtfOf(const Slice& slice);

} // namespace de
