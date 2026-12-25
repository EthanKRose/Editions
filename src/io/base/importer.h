#pragma once

#include "core/base/result.h"
#include "core/model/document.h"
#include "io/base/byte_stream.h"
#include "io/base/cancel_token.h"
#include "io/base/limits.h"
#include "io/base/loss_report.h"
#include "io/base/text_form.h"

namespace de {

// A valid document and what is not in it as it was in the file.
struct ImportResult {
    Document document;
    LossReport report;
    // Something is missing because a part of the file is damaged. Saving over the file needs a warning.
    bool isPartial = false;
    // A template: it opens as a new document without a file of its own.
    bool isTemplate = false;
    TextForm form = {}; // of a text file, for ExportContext
};

// Reads one format. The file is hostile input. Runs on a worker.
class Importer {
public:
    Importer() = default;
    virtual ~Importer() = default;
    Importer(const Importer&) = delete;
    Importer(Importer&&) = delete;
    Importer& operator=(const Importer&) = delete;
    Importer& operator=(Importer&&) = delete;

    virtual Result<ImportResult> read(ByteSource& source, const Limits& limits,
                                      const CancelToken& cancel) = 0;
};

} // namespace de
