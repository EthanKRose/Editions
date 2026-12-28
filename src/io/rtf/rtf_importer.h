#pragma once

#include "core/base/result.h"
#include "core/commands/slice.h"
#include "core/style/default_document.h"
#include "io/base/importer.h"

#include <utility>

namespace de {

// Reads RTF files (SPEC 8.5). Nothing is fetched, and embedded objects are not looked at.
class RtfImporter : public Importer {
public:
    // The content takes the place of that of `blank`, and so do the page and the styles that the file has.
    explicit RtfImporter(Document blank = defaultDocument(PageSize::A4)) : blank_(std::move(blank)) {}

    Result<ImportResult> read(ByteSource& source, const Limits& limits, const CancelToken& cancel) override;

private:
    Document blank_;
};

struct RtfPiece {
    Slice slice; // empty if there is neither text nor a picture or a break, whatever else there is
    LossReport report;
};
// RTF from the clipboard, to be pasted into the document. Its text looks as it did where it comes from, but a
// style of the same name as one of the document is that one.
Result<RtfPiece> readRtfSlice(ByteSource& source, const Document& target, const Limits& limits,
                              const CancelToken& cancel = {});

} // namespace de
