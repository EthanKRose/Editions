#pragma once

#include "core/derived/field_values.h"
#include "core/derived/list_labels.h"
#include "core/model/document.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "core/style/resolver.h"
#include "io/base/exporter.h"
#include "io/base/loss_report.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Some of the content of a paragraph with one look: text, a picture or a break.
struct ShownPiece {
    std::u16string text;
    Ref<Image> image; // set: there is no text
    bool isPageBreak = false, isColumnBreak = false;
    Ref<RunProps> direct = emptyOf<RunProps>(); // of the run
    Ref<RunProps> look = emptyOf<RunProps>();   // effective
    Ref<Link> link;
};

// A document for formats that have only its text and some of its formatting: tracked changes are accepted,
// fields are the text they show, on the pages of the context if it has them, and hidden text is not there.
// Counts what is lost by that, and what else the writer tells it. For one thread.
//
// For a format that has formatting, hidden text and breaks of columns are pieces as well, and the page and
// the looks of the styles do not count as lost.
enum class ShownFor : std::uint8_t { Text, Formatting };
class ShownDocument {
public:
    ShownDocument(const Document& document, const ExportContext& context, ShownFor purpose = ShownFor::Text);

    const Document& document() const { return document_; }
    const BlockList& body() const { return document_.stories->body()->blocks; }
    StyleResolver& styles() { return resolver_; }
    std::vector<ShownPiece> piecesOf(const Paragraph& paragraph, const TablePlace& place);

    void lose(std::u16string_view what) { report_.add(LossSeverity::Lost, LossCode::NotInFormat, what); }
    LossReport takeReport() { return std::move(report_); }

private:
    Document acceptAll();
    void countParts(const Document& before);

    ShownFor purpose_;
    Document document_;
    decltype(ExportContext::pageValues) pages_; // first
    FieldValues fields_;
    StyleResolver resolver_;
    LossReport report_;
};

// Where a cell is.
TablePlace placeOf(const Table& table, std::uint32_t row, std::uint32_t column);

} // namespace de
