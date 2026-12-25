#pragma once

#include "core/base/result.h"
#include "core/model/inline.h"
#include "core/style/default_document.h"
#include "io/base/importer.h"

#include <functional>
#include <string_view>
#include <utility>

namespace de {

// Gives the picture that a Markdown file names, in the size it is to have, or says why there is none. It
// decides what may be read; the address is as in the file, and that is hostile.
using PictureLoader = std::function<Result<Image>(std::string_view address)>;

// Reads Markdown (SPEC 8.5): CommonMark with tables and strikethrough. HTML is text. Nothing is fetched, and
// only `load` reads other files. A picture that it does not give is kept as text with a style of its own,
// from which MarkdownExporter makes a picture again.
class MarkdownImporter : public Importer {
public:
    // The blocks take the place of those of `blank`, which has the page and the styles. Without `load` no
    // picture is read.
    explicit MarkdownImporter(Document blank = defaultDocument(PageSize::A4), PictureLoader load = {})
        : blank_(std::move(blank)), load_(std::move(load)) {}

    Result<ImportResult> read(ByteSource& source, const Limits& limits, const CancelToken& cancel) override;

private:
    Document blank_;
    PictureLoader load_;
};

} // namespace de
