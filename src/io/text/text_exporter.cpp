#include "io/text/text_exporter.h"

#include "io/base/limits.h"
#include "io/base/shown_text.h"
#include "io/base/text_form.h"

#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string>
#include <utility>
#include <variant>

namespace de {

namespace {

class TextWriter {
public:
    TextWriter(const Document& document, const ExportContext& context, const CancelToken& cancel)
        : shown_(document, context), cancel_(cancel) {
        add(shown_.body(), {});
    }

    const std::u16string& text() const { return text_; }
    LossReport takeReport() { return shown_.takeReport(); }

private:
    // Recurses with the nesting of blocks, which importers and commands cap (SPEC 8.6).
    void add(const BlockList& blocks, const TablePlace& place) {
        for (const Block& block : blocks) {
            if (cancel_.stop_requested())
                return;
            std::visit([&](const auto& node) { add(*node, place); }, block);
        }
    }
    void add(const Paragraph& paragraph, const TablePlace& place) {
        separate();
        next_ = u'\n';
        ParagraphProps direct = *paragraph.props;
        const Ref<ParagraphProps> look = shown_.styles().paragraph(shown_.document(), paragraph.props, place);
        if (look->numbering.value_or(NumId{}) != NumId{})
            shown_.lose(u"numbers and bullets of lists");
        direct.numbering.reset();
        direct.numberingLevel.reset();
        if (direct.style == "Normal")
            direct.style.reset();
        if (direct != ParagraphProps{})
            shown_.lose(u"formatting of paragraphs");

        bool hasLook = false, hasLink = false;
        for (const ShownPiece& piece : shown_.piecesOf(paragraph, place)) {
            if (piece.image)
                shown_.lose(u"pictures");
            else
                text_ += piece.isPageBreak ? u"\f" : piece.text;
            RunProps props = *piece.direct;
            for (auto* each : {&props.language, &props.languageEastAsia, &props.languageComplex})
                each->reset(); // assigning an empty one makes GCC 13 warn of memory without a value
            props.noSpellCheck.reset();
            hasLook = hasLook || props != RunProps{};
            hasLink = hasLink || piece.link;
        }
        if (hasLook)
            shown_.lose(u"formatting of text");
        if (hasLink)
            shown_.lose(u"addresses of links");
    }
    void add(const Table& table, const TablePlace& /*place*/) {
        shown_.lose(u"tables, which become lines");
        for (std::uint32_t row = 0; row < table.rows.size(); ++row) {
            const auto& cells = table.rows[row]->cells;
            for (std::uint32_t column = 0; column < cells.size(); ++column) {
                if (cells[column]->props->verticalMerge == VerticalMerge::Continue)
                    separate(); // what it has does not show, but it keeps its place
                else
                    add(cells[column]->children, placeOf(table, row, column));
                next_ = u'\t';
            }
            next_ = u'\n';
        }
    }
    void add(const FieldBlock& block, const TablePlace& place) {
        shown_.lose(u"fields, which stay as text");
        add(block.children, place);
    }
    void add(const Wrapper& wrapper, const TablePlace& place) {
        shown_.lose(u"content controls, of which the content stays");
        add(wrapper.children, place);
    }
    void add(const OpaqueBlock& /*block*/, const TablePlace& /*place*/) {
        shown_.lose(u"content that Editions keeps but does not know");
    }

    void separate() {
        if (!std::exchange(isFirst_, false))
            text_ += next_;
    }

    ShownDocument shown_;
    const CancelToken& cancel_;
    std::u16string text_;
    char16_t next_ = u'\n';
    bool isFirst_ = true;
};

} // namespace

Result<LossReport> TextExporter::write(const Document& document, const ExportContext& context, ByteSink& sink,
                                       const CancelToken& cancel) {
    try {
        TextWriter writer(document, context, cancel);
        if (cancel.stop_requested())
            return cancelledError();
        const std::string file = encodeText(writer.text(), context.form);
        if (const auto done = sink.write(std::as_bytes(std::span(file))); !done)
            return done.error();
        return writer.takeReport();
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "write a text file"};
    }
}

Result<void> verifyText(const Document& document, ByteSource& file, const CancelToken& cancel,
                        const ExportContext& context) {
    try {
        const auto bytes = readAll(file, Limits().textFile, cancel);
        if (!bytes)
            return bytes.error();
        LossReport report;
        const auto decoded = decodeText(bytes.value(), report);
        if (!decoded)
            return decoded.error();
        const TextWriter writer(document, context, cancel);
        if (cancel.stop_requested())
            return cancelledError();
        if (decoded.value().text != writer.text())
            return Error{
                ErrorCode::InvalidArgument, "the written file does not have the text of the document", {}};
        return {};
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "check a text file"};
    }
}

} // namespace de
