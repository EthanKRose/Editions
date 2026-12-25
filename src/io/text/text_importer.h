#pragma once

#include "core/style/default_document.h"
#include "io/base/importer.h"

#include <utility>

namespace de {

// Reads plain text (SPEC 8.5): each line is a paragraph, a form feed a page break.
class TextImporter : public Importer {
public:
    // The paragraphs take the place of those of `blank`, which has the page and the styles.
    explicit TextImporter(Document blank = defaultDocument(PageSize::A4)) : blank_(std::move(blank)) {}

    Result<ImportResult> read(ByteSource& source, const Limits& limits, const CancelToken& cancel) override;

private:
    Document blank_;
};

} // namespace de
