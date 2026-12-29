#include "io/rtf/rtf_exporter.h"

#include "core/derived/list_labels.h"
#include "io/base/shown_text.h"
#include "io/rtf/rtf_definition_writer.h"
#include "io/rtf/rtf_importer.h"
#include "io/rtf/rtf_look_writer.h"
#include "io/rtf/rtf_pictures.h"
#include "io/rtf/rtf_table_writer.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

enum class Purpose : std::uint8_t { File, Clipboard, Check };

class RtfWriter {
public:
    RtfWriter(const Document& document, const ExportContext& context, Purpose purpose, bool endsOpen,
              const CancelToken& cancel)
        : purpose_(purpose), cancel_(cancel), shown_(document, context, ShownFor::Formatting),
          definitions_(shown_.document(), shown_.styles(), looks_), defaults_(definitions_.defaults()) {
        if (purpose != Purpose::Clipboard)
            definitions_.addAllStyles();
        for (ListLabel& each : computeListLabels(shown_.document()))
            labels_.emplace(each.paragraph, std::move(each));
        collectStarts();
        add(shown_.body());
        if (!endsOpen)
            finishParagraph("\\par");
    }

    // What comes before the content, which decides what is in it.
    std::string start() {
        const std::string styles = definitions_.styleSheet();
        const std::string lists = definitions_.listTables();
        std::string result =
            "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1\n" + looks_.fontTable() + looks_.colorTable();
        if (purpose_ != Purpose::Clipboard)
            result += defaults_;
        result += styles + lists;
        if (purpose_ != Purpose::Clipboard)
            result += page();
        return result;
    }
    const std::string& content() const { return out_; }
    // The text, with an object character for each picture.
    const std::u16string& seen() const { return seen_; }
    LossReport takeReport() {
        if (looks_.hasLostLanguage())
            shown_.lose(u"languages that RTF has no number for");
        return shown_.takeReport();
    }

private:
    std::string page() {
        SectionProps section = *shown_.document().finalSection;
        tellKept(section.unknown);
        tellKept(shown_.document().settings->unknown);
        std::size_t count = 1;
        for (const Block& each : shown_.body())
            if (const auto* const paragraph = std::get_if<Ref<Paragraph>>(&each);
                paragraph != nullptr && (*paragraph)->mark.sectionBreak && count++ == 1)
                section = *(*paragraph)->mark.sectionBreak;
        if (count > 1)
            shown_.lose(u"page setup of sections");
        if (section.columnCount.value_or(1) > 1 || section.unequalColumns)
            shown_.lose(u"columns");
        std::string result;
        for (const auto& [word, length] :
             {std::pair("paperw", &section.pageWidth), std::pair("paperh", &section.pageHeight),
              std::pair("margl", &section.marginLeft), std::pair("margr", &section.marginRight),
              std::pair("margt", &section.marginTop), std::pair("margb", &section.marginBottom),
              std::pair("gutter", &section.gutter), std::pair("headery", &section.marginHeader),
              std::pair("footery", &section.marginFooter)})
            if (*length)
                result += rtfTwips(word, **length);
        if (section.landscape.value_or(false))
            result += "\\landscape";
        return result + rtfTwips("deftab", shown_.document().settings->defaultTabStop) + "\n";
    }

    // What is only kept, but for what Word writes to nearly all files and what does not show.
    void tellKept(const UnknownProps& unknown) {
        for (const OpaqueXml& each : unknown.elements) {
            const std::string_view tag = std::string_view(each.xml).substr(0, each.xml.find_first_of(" />"));
            if (!tag.ends_with(":docGrid") && !tag.ends_with(":cnfStyle") && !tag.ends_with(":divId") &&
                !tag.ends_with(":paperSrc") && !tag.ends_with(":printerSettings")) {
                shown_.lose(u"formatting that Editions keeps but does not know");
                return;
            }
        }
    }

    // ---- Blocks
    // --------------------------------------------------------------------------------------------

    // Recurses with the nesting of blocks, which importers and commands cap (SPEC 8.6).
    void add(const BlockList& blocks, const TablePlace& place = {}) {
        for (const Block& block : blocks) {
            if (cancel_.stop_requested())
                return;
            std::visit([&](const auto& node) { add(*node, place); }, block);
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

    void add(const Paragraph& paragraph, const TablePlace& place) {
        tellKept(paragraph.props->unknown);
        if (paragraph.mark.sectionBreak)
            tellKept(paragraph.mark.sectionBreak->unknown);
        const Ref<ParagraphProps> look = startParagraph(paragraph.props, place);
        addLabel(paragraph, *look, place);
        const std::size_t before = out_.size();
        addPieces(paragraph, place);
        const bool isEmpty = out_.size() == before;
        mark_ = "{\\plain" +
                characters(paragraph.mark.props, *shown_.styles().run(shown_.document(), paragraph.props,
                                                                      paragraph.mark.props, place));
        if (!paragraph.mark.sectionBreak || purpose_ == Purpose::Clipboard)
            return;
        // Of an empty paragraph, programs take \sect alone for no paragraph at all.
        finishParagraph(isEmpty ? "\\par\\sect" : "\\sect");
        out_ += "\\sectd";
        if (const auto next = nextStarts_.find(paragraph.id);
            next != nextStarts_.end() && next->second == SectionStart::Continuous)
            out_ += "\\sbknone";
        out_ += '\n';
    }

    // How each section starts, which the one before says itself.
    void collectStarts() {
        std::optional<BlockId> last;
        const auto starts = [&](const SectionProps& section) {
            if (last)
                nextStarts_[*last] = section.start.value_or(SectionStart::NextPage);
        };
        for (const Block& each : shown_.body())
            if (const auto* const paragraph = std::get_if<Ref<Paragraph>>(&each);
                paragraph != nullptr && (*paragraph)->mark.sectionBreak) {
                starts(*(*paragraph)->mark.sectionBreak);
                last = (*paragraph)->id;
            }
        starts(*shown_.document().finalSection);
    }

    Ref<ParagraphProps> startParagraph(const Ref<ParagraphProps>& props, const TablePlace& place) {
        finishParagraph("\\par");
        if (hasTable_ && !place.table)
            hasTable_ = false;
        Ref<ParagraphProps> look = shown_.styles().paragraph(shown_.document(), props, place);
        out_ += "\\pard\\plain";
        if (place.table)
            out_ += "\\intbl";
        if (look->style)
            out_ += definitions_.paragraphStyle(*look->style);
        out_ += definitions_.list(look->numbering.value_or(NumId{}), look->numberingLevel.value_or(0));
        out_ += looks_.paragraph(withoutUsual(*look)) + "\n";
        return look;
    }

    // Ends the last paragraph, of which the end depends on what follows.
    void finishParagraph(std::string_view word) {
        if (!mark_)
            return;
        out_ += *mark_ + std::string(word) + "}\n";
        seen_ += u'\n';
        mark_.reset();
    }

    // For programs that do not know lists.
    void addLabel(const Paragraph& paragraph, const ParagraphProps& look, const TablePlace& place) {
        const auto found = labels_.find(paragraph.id);
        if (found == labels_.end() ||
            definitions_.list(look.numbering.value_or(NumId{}), look.numberingLevel.value_or(0)).empty())
            return;
        const RunProps props = withoutUsual(
            *shown_.styles().label(shown_.document(), paragraph.props, paragraph.mark.props, place));
        const LabelSuffix suffix = found->second.suffix;
        out_ += "{\\listtext\\plain" + looks_.characters(props) + " " + rtfText(found->second.text, true) +
                (suffix == LabelSuffix::Tab     ? "\\tab"
                 : suffix == LabelSuffix::Space ? " "
                                                : "") +
                "}";
    }

    // ---- Content of paragraphs
    // -------------------------------------------------------------------------------

    std::string characters(const Ref<RunProps>& direct, const RunProps& look) {
        tellKept(direct->unknown);
        RunProps props = withoutUsual(look);
        if (purpose_ == Purpose::Clipboard)
            props.hidden.reset(); // of the end of a paragraph
        return (props.style ? definitions_.characterStyle(*props.style) : std::string()) +
               looks_.characters(props);
    }

    void addPieces(const Paragraph& paragraph, const TablePlace& place) {
        const Link* open = nullptr;
        const auto follow = [&](const Ref<Link>& link) {
            if (link.get() == open)
                return;
            if (open != nullptr)
                out_ += "}}";
            open = link && (!link->url.empty() || !link->anchor.empty()) ? link.get() : nullptr;
            if (open != nullptr)
                out_ += "{\\field{\\*\\fldinst{" + code(*open) + "}}{\\fldrslt";
        };
        for (const ShownPiece& piece : shown_.piecesOf(paragraph, place)) {
            if (purpose_ == Purpose::Clipboard && piece.look->hidden.value_or(false))
                continue;
            if (piece.image && pictureKindOf(piece.image->blob.bytes()) == RtfPictureKind::Other) {
                shown_.lose(piece.image->blob.bytes().empty() ? u"pictures that are not in the document"
                                                              : u"pictures other than PNG and JPEG");
                continue;
            }
            follow(piece.link && piece.link->url.empty() && piece.link->anchor.empty() ? nullptr
                                                                                       : piece.link);
            out_ += "{\\plain" + characters(piece.direct, *piece.look);
            if (piece.image) {
                addPicture(*piece.image);
            } else if (piece.isPageBreak || piece.isColumnBreak) {
                out_ += piece.isPageBreak ? "\\page " : "\\column ";
            } else {
                const std::u16string* const font = piece.look->fontAscii ? &*piece.look->fontAscii : nullptr;
                const std::u16string* const complex =
                    piece.look->fontComplex ? &*piece.look->fontComplex : font;
                const bool isSymbol = piece.look->symbolFont || (font != nullptr && isSymbolFont(*font)) ||
                                      (complex != nullptr && isSymbolFont(*complex));
                out_ += " " + rtfText(piece.text, isSymbol);
                seen_ += piece.text;
            }
            out_ += '}';
        }
        follow(nullptr);
    }

    static std::string code(const Link& link) {
        std::u16string result = u"HYPERLINK";
        const auto add = [&](std::u16string_view name, std::u16string_view value) {
            if (value.empty())
                return;
            result += name;
            for (const char16_t each : value) {
                if (each == u'"' || each == u'\\')
                    result += u'\\';
                result += each;
            }
            result += u'"';
        };
        add(u" \"", link.url);
        add(u" \\l \"", link.anchor);
        add(u" \\o \"", link.tooltip);
        return rtfText(result);
    }

    void addPicture(const Image& image) {
        const std::span<const std::byte> bytes = image.blob.bytes();
        seen_ += objectCharacter;
        if (image.layout)
            shown_.lose(u"places of pictures, which stand in the line");
        if (purpose_ == Purpose::Check)
            return;
        // The size of all of it, of which some is cut off.
        struct Direction {
            std::int64_t goal, first, last;
        };
        const auto measure = [](Emu shown, std::int32_t first, std::int32_t last) {
            constexpr std::int64_t whole = 100'000, most = std::int64_t{1440} * 10 * 22;
            const std::int64_t twips =
                std::clamp<std::int64_t>((shown + emuPerTwip / 2) / emuPerTwip, 1, most);
            const std::int64_t left = whole - first - last;
            if (left < whole / 100 || left > 10 * whole) // nothing sane is left
                return Direction{twips, 0, 0};
            const std::int64_t goal = std::clamp<std::int64_t>((twips * whole + left / 2) / left, 1, most);
            const std::int64_t cut = goal * first / whole; // no overflow: `first` has 32 bits
            return Direction{goal, cut, goal - twips - cut};
        };
        const Direction across = measure(image.width, image.crop.left, image.crop.right);
        const Direction down = measure(image.height, image.crop.top, image.crop.bottom);
        out_ += "{\\*\\shppict{\\pict";
        if (!image.altText.empty())
            out_ += "{\\*\\picprop{\\sp{\\sn wzDescription}{\\sv " + rtfText(image.altText) + "}}}";
        out_ += rtfWord("picwgoal", across.goal) + rtfWord("pichgoal", down.goal);
        for (const auto& [word, number] :
             {std::pair("piccropl", across.first), std::pair("piccropr", across.last),
              std::pair("piccropt", down.first), std::pair("piccropb", down.last)})
            if (number != 0)
                out_ += rtfWord(word, number);
        out_ += rtfWord("picw", image.pixelWidth) + rtfWord("pich", image.pixelHeight) +
                (pictureKindOf(bytes) == RtfPictureKind::Png ? "\\pngblip" : "\\jpegblip");
        constexpr std::string_view digits = "0123456789abcdef";
        constexpr std::size_t line = 64;
        out_.reserve(out_.size() + bytes.size() * 2 + bytes.size() / line + 8);
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            if (i % line == 0)
                out_ += '\n';
            const auto each = std::to_integer<std::size_t>(bytes[i]);
            out_ += digits[each / 16];
            out_ += digits[each % 16];
        }
        out_ += "}}";
    }

    // ---- Tables
    // ----------------------------------------------------------------------------------------------

    void add(const Table& table, const TablePlace& place) {
        tellKept(table.props->unknown);
        for (const Ref<Row>& row : table.rows) {
            tellKept(row->props->unknown);
            for (const Ref<Cell>& cell : row->cells)
                tellKept(cell->props->unknown);
        }
        if (place.table) {
            shown_.lose(u"tables in tables, which become lines");
            addLines(table, place);
            return;
        }
        finishParagraph("\\par");
        if (hasTable_) { // RTF would make one of them
            shown_.lose(u"tables without a line between them");
            out_ += "\\pard\\plain\\fs2\\par\n";
            seen_ += u'\n';
        }
        RtfTableWriter writer(table, shown_, looks_);
        for (std::uint32_t row = 0; row < table.rows.size(); ++row) {
            const std::vector<Ref<Cell>>& cells = table.rows[row]->cells;
            if (cells.empty() || cancel_.stop_requested())
                continue;
            out_ += writer.row(row);
            for (std::uint32_t column = 0; column < cells.size(); ++column) {
                add(cells[column]->children, placeOf(table, row, column));
                if (mark_) {
                    finishParagraph("\\cell");
                } else {
                    out_ += "\\pard\\plain\\intbl\\cell\n";
                    seen_ += u'\n';
                }
            }
            out_ += "\\row\n";
        }
        hasTable_ = true;
    }

    // A paragraph for each row, with tabs between the cells and line breaks between their paragraphs.
    void addLines(const Table& table, const TablePlace& around) {
        for (std::uint32_t row = 0; row < table.rows.size(); ++row) {
            static_cast<void>(startParagraph(emptyOf<ParagraphProps>(), around));
            const std::vector<Ref<Cell>>& cells = table.rows[row]->cells;
            for (std::uint32_t column = 0; column < cells.size(); ++column) {
                if (column > 0) {
                    out_ += "\\tab ";
                    seen_ += u'\t';
                }
                bool isFirst = true;
                addInLine(cells[column]->children, placeOf(table, row, column), isFirst);
            }
            mark_ = "{\\plain";
        }
    }
    // Recurses as add().
    void addInLine(const BlockList& blocks, const TablePlace& place, bool& isFirst) {
        for (const Block& block : blocks) {
            if (const auto* const paragraph = std::get_if<Ref<Paragraph>>(&block)) {
                if (!std::exchange(isFirst, false)) {
                    out_ += "\\line ";
                    seen_ += u'\n';
                }
                tellKept((*paragraph)->props->unknown);
                addPieces(**paragraph, place);
            } else if (const auto* const field = std::get_if<Ref<FieldBlock>>(&block)) {
                addInLine((*field)->children, place, isFirst);
            } else if (const auto* const wrapper = std::get_if<Ref<Wrapper>>(&block)) {
                addInLine((*wrapper)->children, place, isFirst);
            } else if (const auto* const table = std::get_if<Ref<Table>>(&block)) {
                for (std::uint32_t row = 0; row < (*table)->rows.size(); ++row)
                    for (std::uint32_t column = 0; column < (*table)->rows[row]->cells.size(); ++column)
                        addInLine((*table)->rows[row]->cells[column]->children, placeOf(**table, row, column),
                                  isFirst);
            }
        }
    }

    Purpose purpose_;
    CancelToken cancel_;
    ShownDocument shown_;
    RtfLookWriter looks_;
    RtfDefinitionWriter definitions_;
    std::string defaults_;
    std::unordered_map<BlockId, ListLabel> labels_;
    std::unordered_map<BlockId, SectionStart> nextStarts_; // by the paragraph that ends the section before

    std::string out_;
    std::u16string seen_;
    std::optional<std::string> mark_; // of the paragraph that has not ended yet
    bool hasTable_ = false;           // the last block is one
};

std::span<const std::byte> bytesOf(const std::string& text) { return std::as_bytes(std::span(text)); }

} // namespace

Result<LossReport> RtfExporter::write(const Document& document, const ExportContext& context, ByteSink& sink,
                                      const CancelToken& cancel) {
    try {
        RtfWriter writer(document, context, Purpose::File, false, cancel);
        if (cancel.stop_requested())
            return cancelledError();
        for (const std::string& each : {writer.start(), writer.content(), std::string("}\n")})
            if (const auto done = sink.write(bytesOf(each)); !done)
                return done.error();
        return writer.takeReport();
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "write an RTF file"};
    }
}

Result<void> verifyRtf(const Document& document, ByteSource& file, const CancelToken& cancel,
                       const ExportContext& context) {
    try {
        const auto read = RtfImporter().read(file, {}, cancel);
        if (!read)
            return read.error();
        const RtfWriter wanted(document, context, Purpose::Check, false, cancel);
        const RtfWriter written(read.value().document, {}, Purpose::Check, false, cancel);
        if (cancel.stop_requested())
            return cancelledError();
        if (read.value().isPartial || written.seen() != wanted.seen())
            return Error{
                ErrorCode::InvalidArgument, "the written file does not have the text of the document", {}};
        return {};
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "check an RTF file"};
    }
}

std::string rtfOf(const Slice& slice) {
    RtfWriter writer(slice.content, {}, Purpose::Clipboard, slice.openEnd, {});
    return writer.start() + writer.content() + "}\n";
}

} // namespace de
