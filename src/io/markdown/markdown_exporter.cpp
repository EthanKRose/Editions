#include "io/markdown/markdown_exporter.h"

#include "core/style/list_level.h"
#include "core/style/style_index.h"
#include "io/base/limits.h"
#include "io/base/shown_text.h"
#include "io/base/text_form.h"
#include "io/base/unicode.h"
#include "io/markdown/markdown_importer.h"
#include "io/markdown/markdown_inline.h"
#include "io/markdown/markdown_names.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

constexpr std::uint32_t largestNumber = 999'999'999; // that a list may have
constexpr std::size_t mostLength = Limits().textFile;
constexpr Emu step = fromPoints(36); // of the indents that the reader gives

// The number of each list paragraph, whatever its list shows of it.
std::unordered_map<BlockId, std::uint32_t> numbersOf(Document document) {
    Numbering plain = *document.numbering;
    const auto simplify = [](NumberingLevel& level) {
        level.format = NumberFormat::Decimal;
        level.text = {u'%', static_cast<char16_t>(u'1' + level.level)};
        level.legal = false;
    };
    for (AbstractNumbering& each : plain.abstracts)
        std::ranges::for_each(each.levels, simplify);
    for (NumberingInstance& each : plain.instances)
        for (LevelOverride& changed : each.overrides)
            if (changed.definition)
                simplify(*changed.definition);
    document.numbering = std::make_shared<const Numbering>(std::move(plain));

    std::unordered_map<BlockId, std::uint32_t> result;
    for (const ListLabel& label : computeListLabels(document)) {
        std::uint64_t number = 0;
        for (const char16_t digit : label.text)
            if (digit >= u'0' && digit <= u'9' && number <= largestNumber)
                number = number * 10 + (digit - u'0');
        result.emplace(label.paragraph,
                       static_cast<std::uint32_t>(std::min<std::uint64_t>(number, largestNumber)));
    }
    return result;
}

class MarkdownWriter {
public:
    MarkdownWriter(const Document& document, const ExportContext& context, const CancelToken& cancel)
        : shown_(document, context), pictures_(context.form.pictures), cancel_(cancel),
          styles_(*shown_.document().styles), levels_(*shown_.document().numbering, styles_),
          numbers_(numbersOf(shown_.document())), labels_(labelsOf(context.form.definitions)) {
        for (ListLabel& label : computeListLabels(shown_.document()))
            listLabels_.emplace(label.paragraph, std::move(label.text));
        add(shown_.body());
        endCode();
    }

    const std::string& file() const { return out_; }
    const std::u16string& seen() const { return seen_; }
    // It has stopped, as nobody could open the file again.
    bool isTooLong() const { return out_.size() > mostLength; }
    LossReport takeReport() { return shown_.takeReport(); }

private:
    // A list that the next item can go on with. The outermost first.
    struct Open {
        NumId list;
        std::uint32_t level = 0;
        bool isBulleted = false;
        char delimiter = '.';
        std::uint32_t number = 0;
        std::size_t indent = 0; // of what is under its items, from that of the list
    };
    // A block of code that may go on.
    struct Code {
        std::u16string style, text;
    };
    // A paragraph as its style and list make it.
    struct Look {
        Ref<ParagraphProps> props;
        std::u16string_view style; // its name
        const NumberingLevel* level = nullptr;
        std::uint32_t steps = 0; // direct indent
    };

    // Recurses with the nesting of blocks, which importers and commands cap (SPEC 8.6).
    void add(const BlockList& blocks) {
        for (const Block& block : blocks) {
            if (cancel_.stop_requested() || isTooLong())
                return;
            std::visit([&](const auto& node) { add(*node); }, block);
        }
    }
    void add(const FieldBlock& block) {
        shown_.lose(u"fields, which stay as text");
        add(block.children);
    }
    void add(const Wrapper& wrapper) {
        shown_.lose(u"content controls, of which the content stays");
        add(wrapper.children);
    }
    void add(const OpaqueBlock& /*block*/) { shown_.lose(u"content that Editions keeps but does not know"); }

    // ---- Paragraphs ----

    Look lookOf(const Paragraph& paragraph, const TablePlace& place) {
        Look look;
        look.props = shown_.styles().paragraph(shown_.document(), paragraph.props, place);
        if (const Style* style = styles_.find(look.props->style.value_or(""), StyleKind::Paragraph))
            look.style = style->name;
        const ListLevel* const level =
            levels_.find(look.props->numbering.value_or(NumId{}), look.props->numberingLevel.value_or(0));
        look.level = level ? level->level : nullptr;
        look.steps = static_cast<std::uint32_t>(
            std::clamp<Emu>(paragraph.props->indentStart.value_or(0) / step, 0, maxListLevel + 1));
        return look;
    }
    static bool isCode(const Look& look) {
        return look.style == codeBlockName || look.style.starts_with(languageName);
    }
    static bool isQuote(const Look& look) {
        return look.style == quoteName || look.style == u"Intense Quote";
    }
    static bool isHeading(const Look& look) {
        return look.props->outlineLevel.value_or(9) < 9 || look.style == u"Title";
    }

    void add(const Paragraph& paragraph) {
        const Look look = lookOf(paragraph, {});
        if (!goesOnWithCode(look))
            endCode();
        const std::vector<MarkdownPiece> pieces = piecesOf(paragraph, look, {});
        const bool isLine = pieces.empty() && look.props->borderBottom &&
                            look.props->borderBottom->style != BorderStyle::None;
        countLosses(paragraph, look, isLine);

        if (isHeading(look)) {
            addHeading(paragraph, look, pieces);
        } else if (look.level) {
            addItem(paragraph, look, pieces);
        } else if (isCode(look)) {
            addCode(look, pieces);
        } else if (isLine) {
            startBlock(0);
            out_ += "---\n";
        } else if (pieces.empty()) {
            return; // there are no empty ones
        } else if (isQuote(look)) {
            const Emu indent = look.props->indentStart.value_or(0) / step;
            startBlock(static_cast<std::size_t>(std::clamp<Emu>(indent, 1, mostQuotes)));
            addText(pieces, MarkdownPlace::Paragraph, quotePrefix(quotes_));
        } else {
            const bool isUnderItem = look.style == u"List Paragraph" && look.steps > 0 && !open_.empty();
            if (isUnderItem && isUnderEmptyItem(look.steps)) {
                out_.back() = ' '; // it becomes the text of the item
                if (blankForEmpty_)
                    out_.erase(*blankForEmpty_, 1);
                hasEmptyItem_ = false;
                write(out_, pieces, MarkdownPlace::ListItem, indentOf(open_.size()));
                out_ += '\n';
                return;
            }
            startBlock(0, isUnderItem ? look.steps : 0);
            addText(pieces, MarkdownPlace::Paragraph, indentOf(open_.size()));
        }
    }

    void write(std::string& out, std::vector<MarkdownPiece> pieces, MarkdownPlace place,
               std::string_view prefix) {
        appendMarkdown(out, seen_, std::move(pieces), place, prefix, labels_);
    }
    void addText(const std::vector<MarkdownPiece>& pieces, MarkdownPlace place, const std::string& prefix) {
        out_ += prefix;
        write(out_, pieces, place, prefix);
        out_ += '\n';
    }

    void addHeading(const Paragraph& paragraph, const Look& look, std::vector<MarkdownPiece> pieces) {
        if (pieces.empty())
            return;
        startBlock(0);
        const std::u16string& label = listLabels_[paragraph.id];
        if (look.level && !label.empty())
            pieces.insert(pieces.begin(), {label + u' ', {}});
        // Its style is bold when it is read again.
        for (MarkdownPiece& piece : pieces) {
            if ((piece.look.marks & MarkdownLook::Bold) != 0)
                shown_.lose(u"formatting of text");
            piece.look.marks = static_cast<std::uint8_t>(piece.look.marks & ~unsigned{MarkdownLook::Bold});
        }
        const std::size_t outline = look.props->outlineLevel.value_or(9);
        const std::size_t level = outline >= 9 ? 1 : std::min<std::size_t>(outline + 1, 6); // else a title
        out_ += std::string(level, '#') + ' ';
        write(out_, std::move(pieces), MarkdownPlace::Heading, "");
        out_ += '\n';
    }

    // How many items a block of code stands under.
    std::size_t depthOf(const Look& look) const { return std::min<std::size_t>(look.steps, open_.size()); }
    // A line of code may be a paragraph of its own, so those that follow one another are one block. It is
    // written when something else comes.
    void addCode(const Look& look, const std::vector<MarkdownPiece>& pieces) {
        if (code_) {
            code_->text += u'\n';
        } else {
            const std::size_t depth = depthOf(look);
            startBlock(0, depth, depth > 0 && isUnderEmptyItem(depth));
            code_ = {std::u16string(look.style), {}};
        }
        for (const MarkdownPiece& piece : pieces) {
            code_->text += piece.text;
            if (piece.look.marks != 0 || piece.look.link)
                shown_.lose(u"formatting of text");
        }
    }
    bool goesOnWithCode(const Look& look) const {
        return code_ && isCode(look) && !isHeading(look) && !look.level && look.style == code_->style &&
               depthOf(look) == open_.size();
    }
    void endCode() {
        if (!code_)
            return;
        const Code code = std::move(*code_);
        code_.reset();
        const std::u16string_view text(code.text), style(code.style);
        const std::string prefix = indentOf(open_.size());
        appendSeen(seen_, text);
        const std::string fence(std::max<std::size_t>(longestRun(text, u'`') + 1, 3), '`');
        out_ += prefix + fence;
        if (style.starts_with(languageName))
            if (const std::string language = toUtf8(style.substr(languageName.size())); isLanguage(language))
                out_ += language;
        out_ += '\n';
        const bool isEmpty = text.find_first_not_of(u" \t") == std::u16string_view::npos;
        for (std::size_t start = 0; start <= text.size() && !isEmpty;) {
            const std::size_t end = std::min(text.find(u'\n', start), text.size());
            const std::u16string_view line = text.substr(start, end - start);
            if (line.find_first_not_of(u" \t") != std::u16string_view::npos)
                out_ += prefix + toUtf8(line);
            out_ += '\n';
            start = end + 1;
        }
        out_ += prefix + fence + '\n';
    }

    // ---- Lists ----

    std::string indentOf(std::size_t depth) const {
        std::size_t width = 0;
        for (std::size_t i = 0; i < depth; ++i)
            width += open_[i].indent;
        return std::string(width, ' ');
    }
    static std::string quotePrefix(std::size_t quotes) {
        std::string result;
        for (; quotes > 0; --quotes)
            result += "> ";
        return result;
    }
    // A blank line would end an item without text.
    bool isUnderEmptyItem(std::size_t depth) const { return hasEmptyItem_ && depth >= open_.size(); }

    // Everything but items of lists: what comes is a block in so many quotes, or under so many items.
    void startBlock(std::size_t quotes, std::size_t depth = 0, bool isTight = false) {
        endCode();
        if (!out_.empty() && !isTight) {
            std::string between = quotePrefix(std::min(quotes, quotes_));
            if (!between.empty())
                between.pop_back();
            out_ += between + '\n';
        }
        quotes_ = quotes;
        open_.resize(std::min(depth, open_.size()));
        hasEmptyItem_ = false;
    }

    void addItem(const Paragraph& paragraph, const Look& look, const std::vector<MarkdownPiece>& pieces) {
        Open item;
        item.list = look.props->numbering.value_or(NumId{});
        item.level = std::min(look.props->numberingLevel.value_or(0), maxListLevel);
        item.isBulleted =
            look.level->format == NumberFormat::Bullet || look.level->format == NumberFormat::None;
        item.number = numbers_[paragraph.id];

        const std::size_t before = open_.size();
        std::optional<Open> last; // the list at the same place
        while (!open_.empty() && open_.back().level >= item.level) {
            last = open_.back();
            open_.pop_back();
        }
        const bool goesOn = last && last->isBulleted == item.isBulleted &&
                            (item.isBulleted || (last->list == item.list && last->level == item.level));
        if (goesOn) {
            item.number = std::min(last->number + 1, largestNumber);
            item.delimiter = last->delimiter;
        } else if (last && !last->isBulleted && last->delimiter == '.') {
            item.delimiter = ')'; // else it would go on with that list
        }
        const std::string sign =
            item.isBulleted ? std::string("-") : std::to_string(item.number) + item.delimiter;
        item.indent = sign.size() + 1;
        if (!item.isBulleted && listLabels_[paragraph.id] != toUtf16(std::to_string(item.number) + '.'))
            shown_.lose(u"numbers of lists other than 1, 2, 3");

        // What could not stand right behind the text of an item needs a blank line.
        const bool isInEmptyItem = hasEmptyItem_ && open_.size() == before;
        const bool wouldBeTight = isInEmptyItem || goesOn || (!last && (item.isBulleted || item.number == 1));
        const bool isTight = wouldBeTight && (isInEmptyItem || goesOn || !pieces.empty());
        blankForEmpty_.reset();
        if (!out_.empty() && (before == 0 || !isTight)) {
            if (before > 0 && wouldBeTight)
                blankForEmpty_ = out_.size();
            out_ += '\n';
        }
        quotes_ = 0;
        out_ += indentOf(open_.size()) + sign;
        open_.push_back(item);
        hasEmptyItem_ = pieces.empty();
        if (!pieces.empty()) {
            out_ += ' ';
            write(out_, pieces, MarkdownPlace::ListItem, indentOf(open_.size()));
        }
        out_ += '\n';
    }

    // ---- Tables ----

    static std::size_t columnsOf(const Row& row) {
        std::size_t result = row.props->gridBefore.value_or(0);
        for (const Ref<Cell>& cell : row.cells)
            result += std::max(cell->props->gridSpan.value_or(1), 1U);
        return result;
    }

    void add(const Table& table) {
        endCode();
        std::size_t columns = 0;
        for (const Ref<Row>& row : table.rows)
            columns = std::max(columns, columnsOf(*row));
        if (columns == 0)
            return;
        startBlock(0);
        std::vector<Alignment> alignments;
        for (std::uint32_t row = 0; row < table.rows.size(); ++row) {
            if (cancel_.stop_requested())
                return;
            addRow(table, row, columns, alignments);
            if (row > 0)
                continue;
            out_ += '|';
            for (std::size_t column = 0; column < columns && !isTooLong(); ++column) {
                const Alignment each = alignmentOf(alignments, column);
                out_ += each == Alignment::Center ? " :---: |"
                        : each == Alignment::End  ? " ---: |"
                                                  : " --- |";
            }
            out_ += '\n';
        }
    }
    // The first row decides it; those behind its last cell have none.
    static Alignment alignmentOf(const std::vector<Alignment>& all, std::size_t column) {
        return column < all.size() ? all[column] : Alignment::Start;
    }
    void addRow(const Table& table, std::uint32_t row, std::size_t columns,
                std::vector<Alignment>& alignments) {
        const Row& from = *table.rows[row];
        std::size_t at = 0;
        const auto fillTo = [&](std::size_t end) {
            for (; at < end && !isTooLong(); ++at)
                out_ += "  |";
        };
        out_ += '|';
        fillTo(from.props->gridBefore.value_or(0));
        for (std::uint32_t column = 0; column < from.cells.size() && !isTooLong(); ++column) {
            const Cell& cell = *from.cells[column];
            const std::uint32_t span = std::max(cell.props->gridSpan.value_or(1), 1U);
            if (span > 1 || cell.props->verticalMerge == VerticalMerge::Start)
                shown_.lose(u"merged cells");
            std::vector<MarkdownPiece> pieces;
            std::optional<Alignment> alignment;
            if (cell.props->verticalMerge != VerticalMerge::Continue) // else it does not show
                addCell(cell.children, placeOf(table, row, column), pieces, alignment);
            if (row == 0) {
                alignments.resize(at + 1, Alignment::Start);
                alignments[at] = alignment.value_or(Alignment::Start);
            } else if (alignment && *alignment != alignmentOf(alignments, at)) {
                shown_.lose(u"formatting of paragraphs");
            }
            out_ += ' ';
            write(out_, std::move(pieces), MarkdownPlace::Cell, "");
            out_ += " |";
            ++at;
            fillTo(at + span - 1);
        }
        fillTo(columns);
        out_ += '\n';
    }

    // All text of a cell in one paragraph. Recurses with the nesting of blocks.
    void addCell(const BlockList& blocks, const TablePlace& place, std::vector<MarkdownPiece>& pieces,
                 std::optional<Alignment>& alignment) {
        for (const Block& block : blocks) {
            if (const auto* held = std::get_if<Ref<Paragraph>>(&block)) {
                const Paragraph& paragraph = **held;
                const Look look = lookOf(paragraph, place);
                countLosses(paragraph, look, false, true);
                std::vector<MarkdownPiece> more = piecesOf(paragraph, look, place);
                if (more.empty())
                    continue;
                if (!pieces.empty())
                    pieces.push_back({u"\n", {}});
                else
                    alignment = look.props->alignment;
                std::ranges::move(more, std::back_inserter(pieces));
                if (isHeading(look) || look.level || isCode(look) || isQuote(look))
                    tellCell();
            } else if (const auto* table = std::get_if<Ref<Table>>(&block)) {
                tellCell();
                for (std::uint32_t row = 0; row < (*table)->rows.size(); ++row)
                    for (std::uint32_t column = 0; column < (*table)->rows[row]->cells.size(); ++column)
                        addCell((*table)->rows[row]->cells[column]->children, placeOf(**table, row, column),
                                pieces, alignment);
            } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
                shown_.lose(u"content controls, of which the content stays");
                addCell((*wrapper)->children, place, pieces, alignment);
            } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
                shown_.lose(u"fields, which stay as text");
                addCell((*field)->children, place, pieces, alignment);
            } else {
                add(*std::get<Ref<OpaqueBlock>>(block));
            }
        }
    }
    void tellCell() { shown_.lose(u"blocks inside of cells"); }

    // ---- Text and what is lost of it ----

    std::vector<MarkdownPiece> piecesOf(const Paragraph& paragraph, const Look& look,
                                        const TablePlace& place) {
        // A heading is bold by its style, and says so by being one.
        const Ref<RunProps> base =
            shown_.styles().run(shown_.document(), paragraph.props, emptyOf<RunProps>(), place);
        std::vector<MarkdownPiece> result;
        bool hasOther = false;
        for (ShownPiece& piece : shown_.piecesOf(paragraph, place)) {
            if (piece.isPageBreak) {
                shown_.lose(u"page breaks");
                continue;
            }
            const auto isNew = [&](std::optional<bool> RunProps::* mark) {
                return (*piece.look.*mark).value_or(false) && !(*base.*mark).value_or(false);
            };
            const Style* const style = styles_.find(piece.look->style.value_or(""), StyleKind::Character);
            const std::u16string_view name = style ? std::u16string_view(style->name) : std::u16string_view();
            unsigned marks = 0;
            if (isNew(&RunProps::bold))
                marks |= MarkdownLook::Bold;
            if (isNew(&RunProps::italic))
                marks |= MarkdownLook::Italic;
            if (isNew(&RunProps::strike) || isNew(&RunProps::doubleStrike))
                marks |= MarkdownLook::Strike;
            if (name == codeName)
                marks |= MarkdownLook::Code;
            if (name == pictureName && !piece.image)
                marks |= MarkdownLook::Picture;
            if (piece.image) {
                const auto known = std::ranges::find(pictures_, piece.image->blob, &NamedPicture::blob);
                piece.text = piece.image->altText;
                if (known != pictures_.end()) {
                    piece.text = pictureText({piece.image->altText, toUtf16(known->address)});
                    marks |= MarkdownLook::Picture;
                } else {
                    shown_.lose(u"pictures");
                }
            }
            hasOther = hasOther || hasOtherFormatting(piece, name);
            if (!piece.text.empty())
                result.push_back({std::move(piece.text), {static_cast<std::uint8_t>(marks), piece.link}});
        }
        if (hasOther && !isCode(look))
            shown_.lose(u"formatting of text");
        return result;
    }

    static bool hasOtherFormatting(const ShownPiece& piece, std::u16string_view style) {
        RunProps props = *piece.direct;
        for (auto* each : {&props.bold, &props.boldComplex, &props.italic, &props.italicComplex,
                           &props.strike, &props.noSpellCheck})
            each->reset();
        for (auto* each : {&props.language, &props.languageEastAsia, &props.languageComplex})
            each->reset(); // assigning an empty one makes GCC 13 warn of memory without a value
        if (style == codeName || style == pictureName || style == u"Strong" || style == u"Emphasis" ||
            (style == u"Hyperlink" && piece.link))
            props.style.reset();
        return props != RunProps{};
    }

    void countLosses(const Paragraph& paragraph, const Look& look, bool isLine, bool isInCell = false) {
        ParagraphProps props = *paragraph.props;
        props.numbering.reset();
        props.numberingLevel.reset();
        const bool isKnown = isHeading(look) || isCode(look) || isQuote(look) || look.style == u"Normal" ||
                             look.style == u"List Paragraph";
        if (isKnown) {
            props.style.reset();
            props.outlineLevel.reset();
        }
        if (isLine)
            props.borderBottom.reset();
        if (isInCell)
            props.alignment.reset(); // see add(Table)
        if (look.steps > 0 && (isCode(look) || isQuote(look) || look.style == u"List Paragraph"))
            props.indentStart.reset();
        if (props != ParagraphProps{})
            shown_.lose(u"formatting of paragraphs");
    }

    ShownDocument shown_;
    const std::vector<NamedPicture>& pictures_;
    const CancelToken& cancel_;
    StyleIndex styles_;
    ListLevels levels_;
    std::unordered_map<BlockId, std::uint32_t> numbers_;
    LinkLabels labels_;
    std::unordered_map<BlockId, std::u16string> listLabels_;

    std::string out_;
    std::u16string seen_;
    std::optional<Code> code_;
    std::vector<Open> open_;
    std::size_t quotes_ = 0;                   // around the last block
    bool hasEmptyItem_ = false;                // the last block is one
    std::optional<std::size_t> blankForEmpty_; // where the blank line is that only an empty item needs
};

} // namespace

Result<LossReport> MarkdownExporter::write(const Document& document, const ExportContext& context,
                                           ByteSink& sink, const CancelToken& cancel) {
    try {
        MarkdownWriter writer(document, context, cancel);
        if (cancel.stop_requested())
            return cancelledError();
        if (writer.isTooLong())
            return tooLarge("the file", mostLength);
        const TextForm& form = context.form;
        std::string text = form.frontMatter + writer.file();
        if (!form.definitions.empty())
            text += (writer.file().empty() ? "" : "\n") + form.definitions;
        const std::string file = encodeText(toUtf16(text), form);
        if (file.size() > mostLength)
            return tooLarge("the file", mostLength);
        if (const auto done = sink.write(std::as_bytes(std::span(file))); !done)
            return done.error();
        return writer.takeReport();
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "write a Markdown file"};
    }
}

Result<void> verifyMarkdown(const Document& document, const ExportContext& context, ByteSource& file,
                            const CancelToken& cancel) {
    try {
        const auto read = MarkdownImporter().read(file, {}, cancel);
        if (!read)
            return read.error();
        const MarkdownWriter wanted(document, context, cancel);
        const MarkdownWriter written(read.value().document, {}, cancel);
        if (cancel.stop_requested())
            return cancelledError();
        const TextForm& form = read.value().form;
        if (written.seen() != wanted.seen() || form.frontMatter != context.form.frontMatter ||
            form.definitions != context.form.definitions)
            return Error{
                ErrorCode::InvalidArgument, "the written file does not have the text of the document", {}};
        return {};
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "check a Markdown file"};
    }
}

} // namespace de
