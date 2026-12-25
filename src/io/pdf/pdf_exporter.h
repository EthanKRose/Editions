#pragma once

#include "io/base/exporter.h"
#include "layout/layout_state.h"

namespace de {

// Writes the pages of a layout as a PDF file, with the painter of the window and nothing that belongs to the
// screen. Fonts are embedded as subsets if they allow that; else their letters are outlines, which cannot be
// searched. Tracked changes show as they do in the layout.
//
// Needs a QGuiApplication; write() may run on any thread.
class PdfExporter : public Exporter {
public:
    explicit PdfExporter(LayoutState layout);

    // Fails unless the layout is complete and of this document. Stops between two pages. The report has the
    // places where the pages show a box instead of the content.
    Result<LossReport> write(const Document& document, const ExportContext& context, ByteSink& sink,
                             const CancelToken& cancel) override;

private:
    LayoutState layout_;
};

} // namespace de
