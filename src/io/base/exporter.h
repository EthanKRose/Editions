#pragma once

#include "core/base/result.h"
#include "core/derived/field_values.h"
#include "core/model/document.h"
#include "io/base/byte_stream.h"
#include "io/base/cancel_token.h"
#include "io/base/file_format.h"
#include "io/base/loss_report.h"
#include "io/base/text_form.h"

#include <cstdint>
#include <map>
#include <string>
#include <utility>

namespace de {

// What a writer needs besides the document.
struct ExportContext {
    FieldValues fields;   // of the same version of the document
    std::u16string title; // for formats that have one; may be empty
    // Who saves the document, and when, in UTC like 2026-12-21T10:00:00Z. For formats that say it. Empty: not
    // known, and the file does not tell.
    std::u16string author = {};
    std::string time = {};
    // For whoever chooses the exporter, and how the text file was that this one follows.
    FileFormat format = FileFormat::Docx;
    TextForm form = {};
    // Of the fields that show pages, by paragraph and offset, if the layout of this version is finished. For
    // .docx. A field without a value here keeps its saved result.
    std::map<std::pair<BlockId, std::uint32_t>, FieldValue> pageValues = {};
};

// Writes one format to a sink, never to the file of the user. Runs on a worker.
class Exporter {
public:
    Exporter() = default;
    virtual ~Exporter() = default;
    Exporter(const Exporter&) = delete;
    Exporter(Exporter&&) = delete;
    Exporter& operator=(const Exporter&) = delete;
    Exporter& operator=(Exporter&&) = delete;

    // What the written file does not have. After an error the sink holds an unusable beginning.
    virtual Result<LossReport> write(const Document& document, const ExportContext& context, ByteSink& sink,
                                     const CancelToken& cancel) = 0;
};

} // namespace de
