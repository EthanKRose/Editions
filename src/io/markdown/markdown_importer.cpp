#include "io/markdown/markdown_importer.h"

#include "core/model/validate.h"
#include "core/text/legal_text.h"
#include "io/base/text_form.h"
#include "io/base/unicode.h"
#include "io/markdown/markdown_blocks.h"
#include "io/markdown/markdown_kept.h"
#include "io/markdown/markdown_names.h"

#include <md4c.h>
extern "C" {
#include <entity.h>
}

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr std::uint32_t deepestLevel = 8;

// The characters of `&name;`, `&#1;` or `&#x1;`. What has no meaning stays as it is.
std::string decodeEntity(std::string_view entity) {
    std::string result;
    if (entity.size() > 3 && entity[1] == '#') {
        const bool isHex = entity[2] == 'x' || entity[2] == 'X';
        char32_t value = 0;
        for (const char c : entity.substr(isHex ? 3 : 2, entity.size() - (isHex ? 4 : 3))) {
            const int digit = c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0';
            value = value * (isHex ? 16 : 10) + static_cast<char32_t>(digit); // md4c allows seven digits
        }
        const bool isCharacter = value > 0 && value <= 0x10FFFF && (value < 0xD800 || value > 0xDFFF);
        appendUtf8(result, isCharacter ? value : 0xFFFD);
        return result;
    }
    const ENTITY* const known = entity_lookup(entity.data(), entity.size());
    if (known == nullptr)
        return std::string(entity);
    for (const unsigned value : known->codepoints)
        if (value != 0)
            appendUtf8(result, value);
    return result;
}

std::string textOf(const MD_ATTRIBUTE& attribute) {
    std::string result;
    for (std::size_t i = 0; attribute.size > 0 && attribute.substr_offsets[i] < attribute.size; ++i) {
        const MD_OFFSET start = attribute.substr_offsets[i];
        const std::string_view piece(attribute.text + start, attribute.substr_offsets[i + 1] - start);
        if (attribute.substr_types[i] == MD_TEXT_ENTITY)
            result += decodeEntity(piece);
        else
            result += piece;
    }
    return result;
}

std::u16string legalUtf16(std::string_view text) { return legalText(toUtf16(text)); }

// Makes a document of what md4c finds. md4c is C code, so nothing may be thrown through it.
class Reader {
public:
    Reader(std::string_view source, const Document& blank, const PictureLoader& load, const Limits& limits,
           const CancelToken& cancel, ImportResult& result)
        : source_(source), load_(load), limits_(limits), cancel_(cancel), result_(result),
          definitions_(source), blocks_(blank, limits) {}

    Document read() {
        MD_PARSER parser{};
        parser.flags = MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH;
        parser.enter_block = [](MD_BLOCKTYPE type, void* detail, void* reader) {
            return guarded(reader, [&](Reader& self) { self.enter(type, detail); });
        };
        parser.leave_block = [](MD_BLOCKTYPE type, void* detail, void* reader) {
            return guarded(reader, [&](Reader& self) { self.leave(type, detail); });
        };
        parser.enter_span = [](MD_SPANTYPE type, void* detail, void* reader) {
            return guarded(reader, [&](Reader& self) { self.enterSpan(type, detail); });
        };
        parser.leave_span = [](MD_SPANTYPE type, void* detail, void* reader) {
            return guarded(reader, [&](Reader& self) { self.leaveSpan(type, detail); });
        };
        parser.text = [](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* reader) {
            return guarded(reader, [&](Reader& self) { self.text(type, {text, size}); });
        };
        const int failed = md_parse(source_.data(), static_cast<MD_SIZE>(source_.size()), &parser, this);
        if (thrown_)
            std::rethrow_exception(thrown_);
        if (failed != 0) // it has no other reason
            throw std::bad_alloc();
        bool isComplete = true;
        result_.form.definitions = definitions_.unused(isComplete);
        constexpr const char16_t* what = u"link definitions that nothing uses";
        if (!result_.form.definitions.empty())
            result_.report.add(LossSeverity::Preserved, LossCode::MarkupAsText, what);
        if (!isComplete)
            result_.report.add(LossSeverity::Lost, LossCode::MarkupAsText, what);
        if (definitions_.isNoteUsed())
            result_.report.add(LossSeverity::Approximated, LossCode::MarkupAsText, u"footnotes");
        return blocks_.finish();
    }

private:
    struct List {
        NumId id;
        std::uint32_t level = 0;
        bool isItemWaiting = false; // an item has begun and has no paragraph yet
    };

    template <class Act> static int guarded(void* reader, const Act& act) noexcept {
        Reader& self = *static_cast<Reader*>(reader);
        try {
            if (self.cancel_.stop_requested())
                throw MarkdownStopped{cancelledError()};
            act(self);
            return 0;
        } catch (...) {
            self.thrown_ = std::current_exception();
            return 1;
        }
    }

    // ---- Blocks ----

    void enter(MD_BLOCKTYPE type, void* detail) {
        endItemText();
        isLineStart_ = true;
        hasJoinedLines_ = isForeignTold_ = false;
        foreign_ = nullptr;
        switch (type) {
        case MD_BLOCK_QUOTE:
            if (!lists_.empty() || ++quotes_ > mostQuotes)
                tellNesting();
            break;
        case MD_BLOCK_UL:
            startList(false, 1);
            break;
        case MD_BLOCK_OL:
            startList(true, static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start);
            break;
        case MD_BLOCK_LI:
            lists_.back().isItemWaiting = true;
            break;
        case MD_BLOCK_HR:
        case MD_BLOCK_H:
        case MD_BLOCK_TABLE:
            if (!lists_.empty() || quotes_ > 0)
                tellNesting();
            if (!lists_.empty())
                lists_.back().isItemWaiting = false;
            if (type == MD_BLOCK_HR)
                blocks_.endParagraph({.isLine = true});
            else if (type == MD_BLOCK_TABLE)
                blocks_.startTable(columns_ = static_cast<MD_BLOCK_TABLE_DETAIL*>(detail)->col_count);
            break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD:
            isInCell_ = true;
            ++cell_;
            break;
        case MD_BLOCK_CODE:
            endEmptyItem();
            if (quotes_ > 0)
                tellNesting();
            isInCode_ = true;
            break;
        case MD_BLOCK_HTML:
            tellHtml();
            isInHtml_ = true;
            break;
        default:
            break;
        }
    }

    void leave(MD_BLOCKTYPE type, void* detail) {
        switch (type) {
        case MD_BLOCK_QUOTE:
            if (lists_.empty())
                --quotes_;
            break;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            lists_.pop_back();
            break;
        case MD_BLOCK_LI:
            endItemText();
            endEmptyItem();
            break;
        case MD_BLOCK_H:
            blocks_.endParagraph(
                {.style = "Heading" + std::to_string(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level)});
            break;
        case MD_BLOCK_CODE:
            endCode(textOf(static_cast<MD_BLOCK_CODE_DETAIL*>(detail)->info));
            break;
        case MD_BLOCK_HTML:
        case MD_BLOCK_P:
            isInHtml_ = false;
            lineEnds_ = 0;
            endText();
            break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            const MD_ALIGN align = static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align;
            blocks_.endCell({.alignment = align == MD_ALIGN_CENTER  ? Alignment::Center
                                          : align == MD_ALIGN_RIGHT ? Alignment::End
                                                                    : Alignment::Start});
            hasHeaderCells_ = type == MD_BLOCK_TH;
            isInCell_ = false;
            break;
        }
        case MD_BLOCK_TR:
            blocks_.endRow(hasHeaderCells_);
            tellCellsBeyond();
            break;
        case MD_BLOCK_TABLE:
            blocks_.endTable();
            break;
        default:
            break;
        }
    }

    void startList(bool isNumbered, std::uint32_t start) {
        endEmptyItem();
        if (quotes_ > 0 || lists_.size() > deepestLevel)
            tellNesting();
        const auto level = static_cast<std::uint32_t>(std::min<std::size_t>(lists_.size(), deepestLevel));
        lists_.push_back({isNumbered ? blocks_.numbers(level, start) : blocks_.bullets(), level});
    }

    // md4c names no paragraph in the items of a list without blank lines.
    void endItemText() {
        if (blocks_.hasContent())
            endText();
    }
    void endEmptyItem() {
        if (!lists_.empty() && lists_.back().isItemWaiting)
            endBlock({.style = "ListParagraph"});
    }
    void endText() {
        if (!blocks_.hasContent())
            return;
        MarkdownShape shape;
        if (!lists_.empty()) {
            shape.style = "ListParagraph";
        } else if (quotes_ > 0) {
            shape.style = blocks_.styleOf(quoteName);
            if (quotes_ > 1)
                shape.indent = static_cast<std::uint32_t>(std::min(quotes_, mostQuotes));
        }
        endBlock(std::move(shape));
    }
    // It is the item that has begun, or stands under it.
    void endBlock(MarkdownShape shape, bool isCode = false) {
        if (!lists_.empty()) {
            List& list = lists_.back();
            if (std::exchange(list.isItemWaiting, false)) {
                shape.list = list.id;
                shape.level = list.level;
            } else {
                shape.indent = list.level + 1;
            }
        }
        if (isCode)
            blocks_.endCode(shape);
        else
            blocks_.endParagraph(shape);
    }

    void endCode(const std::string& info) {
        isInCode_ = false;
        indent_ = 0;
        if (code_.ends_with('\n'))
            code_.pop_back();
        blocks_.add(toUtf16(std::exchange(code_, {})), {});
        std::u16string_view name = codeBlockName;
        std::u16string named;
        if (isLanguage(info) && (languages_.contains(info) || languages_.size() < mostLanguages)) {
            languages_.insert(info);
            named = std::u16string(languageName) + toUtf16(info);
            name = named;
        } else if (!info.empty()) {
            result_.report.add(LossSeverity::Lost, LossCode::MarkupAsText, u"the language of code");
        }
        endBlock({.style = blocks_.styleOf(name)}, true);
    }

    // ---- Text ----

    void enterSpan(MD_SPANTYPE type, void* detail) {
        if (type == MD_SPAN_IMG || type == MD_SPAN_A) {
            const MD_ATTRIBUTE& address = type == MD_SPAN_IMG ? static_cast<MD_SPAN_IMG_DETAIL*>(detail)->src
                                                              : static_cast<MD_SPAN_A_DETAIL*>(detail)->href;
            definitions_.sawAddress({address.text, address.size});
        }
        if (type == MD_SPAN_IMG) {
            ++pictures_;
            isLinkEmpty_ = false;
        }
        if (pictures_ > 0)
            return;
        if (type == MD_SPAN_A) {
            const auto& link = *static_cast<MD_SPAN_A_DETAIL*>(detail);
            isLinkEmpty_ = true;
            if (link.href.size == 0)
                result_.report.add(LossSeverity::Lost, LossCode::MarkupAsText, u"links without an address");
            look_.link = linkTo(textOf(link.href), textOf(link.title));
        } else {
            ++open_[markOf(type)];
        }
        setMarks();
    }

    void leaveSpan(MD_SPANTYPE type, void* detail) {
        if (type == MD_SPAN_IMG && --pictures_ == 0) {
            const auto& picture = *static_cast<MD_SPAN_IMG_DETAIL*>(detail);
            if (picture.title.size > 0)
                result_.report.add(LossSeverity::Lost, LossCode::MarkupAsText, u"titles of pictures");
            addPicture(std::exchange(alt_, {}), textOf(picture.src));
            return;
        }
        if (pictures_ > 0)
            return;
        if (type == MD_SPAN_A) {
            if (isLinkEmpty_)
                result_.report.add(LossSeverity::Lost, LossCode::MarkupAsText, u"links without text");
            look_.link = nullptr;
        } else
            --open_[markOf(type)];
        setMarks();
    }

    static std::size_t markOf(MD_SPANTYPE type) {
        return type == MD_SPAN_STRONG ? 0U : type == MD_SPAN_EM ? 1U : type == MD_SPAN_DEL ? 2U : 3U;
    }
    void setMarks() { // one can be inside of another of its kind
        look_.marks = 0;
        for (std::size_t i = 0; i < open_.size(); ++i)
            look_.marks = static_cast<std::uint8_t>(look_.marks | (open_[i] > 0 ? 1U << i : 0U));
    }

    static Ref<Link> linkTo(const std::string& address, std::string title) {
        std::ranges::replace(title, '\n', ' ');
        Link link;
        const bool isPlace = address.size() > 1 && address.front() == '#';
        (isPlace ? link.anchor : link.url) = legalUtf16(isPlace ? address.substr(1) : address);
        link.tooltip = legalUtf16(title);
        return std::make_shared<const Link>(std::move(link));
    }

    void text(MD_TEXTTYPE type, std::string_view text) {
        definitions_.sawText(text);
        isLinkEmpty_ = false;
        if (isInCell_ && isInSource(text)) {
            lastInRow_ = static_cast<std::size_t>(text.data() - source_.data()) + text.size();
            cellOfLast_ = cell_;
        }
        if (isInCode_) {
            addCode(text);
            return;
        }
        if (!isInHtml_)
            lookForForeign(type, text);
        std::string made;
        switch (type) {
        case MD_TEXT_NULLCHAR:
            made = "\xEF\xBF\xBD";
            break;
        case MD_TEXT_BR:
            made = "\n";
            break;
        case MD_TEXT_SOFTBR:
            made = " ";
            break;
        case MD_TEXT_ENTITY:
            made = decodeEntity(text);
            break;
        case MD_TEXT_CODE: // md4c leaves the backslash that keeps a cell from ending
            for (std::size_t i = 0; i < text.size(); ++i)
                if (!isInCell_ || !text.substr(i).starts_with("\\|"))
                    made += text[i];
            break;
        case MD_TEXT_HTML:
            if (!isInHtml_) {
                tellHtml();
            } else if (text == "\n") { // that of the last line is not wanted
                ++lineEnds_;
                return;
            }
            made = std::string(std::exchange(lineEnds_, 0), '\n');
            made += text;
            break;
        default:
            made = text;
        }
        if (pictures_ > 0)
            alt_ += made;
        else
            blocks_.add(toUtf16(made), look_);
    }

    // Markup of other programs, which is text here.
    void lookForForeign(MD_TEXTTYPE type, std::string_view text) {
        if (type == MD_TEXT_SOFTBR || type == MD_TEXT_BR) {
            hasJoinedLines_ = hasJoinedLines_ || type == MD_TEXT_SOFTBR;
            isLineStart_ = true;
        } else if (std::exchange(isLineStart_, false) && isInSource(text)) {
            const auto start = static_cast<std::size_t>(text.data() - source_.data());
            std::string_view line = source_.substr(start, source_.find('\n', start) - start);
            line = line.substr(0, line.find_last_not_of(" \t") + 1);
            if (foreign_ == nullptr)
                foreign_ = foreignBlock(line);
            if (changesFormula(line))
                tellForeign(u"formulas");
        }
        if (foreign_ != nullptr && hasJoinedLines_)
            tellForeign(foreign_);
    }
    void tellForeign(const char16_t* what) { // once for a paragraph
        if (!std::exchange(isForeignTold_, true))
            result_.report.add(LossSeverity::Approximated, LossCode::MarkupAsText, what);
    }

    bool isInSource(std::string_view text) const {
        const std::less<> isBefore;
        return !isBefore(text.data(), source_.data()) &&
               isBefore(text.data(), source_.data() + source_.size());
    }

    // md4c leaves out what a row has more than its table has columns. shortcut: not seen in a row whose other
    // cells are all empty, find the row by its line if that matters.
    void tellCellsBeyond() {
        const std::size_t end = std::min(source_.find('\n', lastInRow_), source_.size());
        for (std::size_t at = lastInRow_; cellOfLast_ > 0 && at < end; ++at)
            if (source_[at] == '\\')
                ++at;
            else if (source_[at] == '|')
                ++cellOfLast_;
            else if (cellOfLast_ > columns_ && source_[at] != ' ' && source_[at] != '\t') {
                result_.report.add(LossSeverity::Lost, LossCode::MarkupAsText,
                                   u"cells beyond the columns of a table");
                break;
            }
        cell_ = cellOfLast_ = 0;
    }

    // md4c turns the tabs before a line into spaces. They mean something in some languages.
    void addCode(std::string_view text) {
        if (!isInSource(text)) {
            if (text == "\n") {
                code_ += '\n';
                indent_ = 0;
            } else {
                indent_ += text.size();
            }
            return;
        }
        if (text.empty())
            return;
        code_ += indentBefore(static_cast<std::size_t>(text.data() - source_.data()));
        code_ += text;
        indent_ = 0;
    }
    // What stands before this place in its line and belongs to the code, which is `indent_` columns.
    std::string indentBefore(std::size_t at) const {
        std::size_t start = at;
        while (start > 0 && (source_[start - 1] == ' ' || source_[start - 1] == '\t'))
            --start;
        const std::string_view before = source_.substr(start, at - start);
        std::size_t columns = 0;
        for (const char each : before)
            columns += each == '\t' ? 4 - columns % 4 : 1;
        const std::size_t others = columns - std::min(columns, indent_); // of the list around it
        const bool isWhole = start == 0 || source_[start - 1] == '\n';
        if (!isWhole || columns < indent_ || before.substr(0, others) != std::string(others, ' '))
            return std::string(indent_, ' ');
        return std::string(before.substr(others));
    }

    // ---- Pictures ----

    void addPicture(const std::string& alt, const std::string& address) {
        const std::u16string altText = legalUtf16(alt);
        if (const Ref<Image> loaded = pictureAt(address)) {
            Image image = *loaded;
            image.altText = altText;
            blocks_.add(std::make_shared<const Image>(std::move(image)), look_);
            return;
        }
        MarkdownLook look = look_;
        look.marks |= MarkdownLook::Picture;
        blocks_.add(pictureText({altText, legalUtf16(address)}), look);
        result_.report.add(LossSeverity::Approximated, LossCode::LinkedPicture, legalUtf16(address));
    }

    Ref<Image> pictureAt(const std::string& address) {
        const auto [found, isNew] = loaded_.try_emplace(address);
        if (!isNew || !load_)
            return found->second;
        Result<Image> image = load_(address);
        const std::size_t size = image ? image.value().blob.bytes().size() : 0;
        if (!image || size > limits_.mediaPart || size > limits_.unpacked - pictureBytes_)
            return nullptr;
        pictureBytes_ += size;
        result_.form.pictures.push_back({image.value().blob, address});
        found->second = std::make_shared<const Image>(std::move(image).value());
        return found->second;
    }

    void tellNesting() {
        result_.report.add(LossSeverity::Approximated, LossCode::MarkupAsText, u"blocks inside of others");
    }
    void tellHtml() { result_.report.add(LossSeverity::Approximated, LossCode::MarkupAsText, u"HTML"); }

    static constexpr std::size_t mostLanguages = 100; // each is a style

    std::string_view source_;
    const PictureLoader& load_;
    const Limits& limits_;
    const CancelToken& cancel_;
    ImportResult& result_;
    LinkDefinitions definitions_;
    MarkdownBlocks blocks_;
    std::exception_ptr thrown_;

    std::vector<List> lists_;
    std::size_t quotes_ = 0;
    bool hasHeaderCells_ = false, isInCell_ = false;

    std::array<std::size_t, 4> open_{}; // spans, by markOf()
    MarkdownLook look_;
    bool isLinkEmpty_ = false;
    const char16_t* foreign_ = nullptr; // what the paragraph begins of other programs
    bool isLineStart_ = true, hasJoinedLines_ = false, isForeignTold_ = false;
    std::size_t columns_ = 0, cell_ = 0; // of the table, and of the row from 1
    std::size_t cellOfLast_ = 0;         // the last of the row that has text, which ends at the next one
    std::size_t lastInRow_ = 0;
    std::size_t pictures_ = 0; // one inside of the other
    std::string alt_;
    std::map<std::string, Ref<Image>> loaded_; // null: not given
    std::uint64_t pictureBytes_ = 0;

    bool isInHtml_ = false;
    std::size_t lineEnds_ = 0; // of the lines of HTML before
    bool isInCode_ = false;
    std::string code_;
    std::size_t indent_ = 0; // columns before the text that comes next
    std::set<std::string> languages_;
};

} // namespace

Result<ImportResult> MarkdownImporter::read(ByteSource& source, const Limits& limits,
                                            const CancelToken& cancel) {
    try {
        ImportResult result;
        std::string text;
        {
            const auto bytes = readAll(source, limits.textFile, cancel);
            if (!bytes)
                return bytes.error();
            auto decoded = decodeText(bytes.value(), result.report);
            if (!decoded)
                return decoded.error();
            result.form = std::move(decoded.value().form);
            text = toUtf8(decoded.value().text);
        }
        if (const std::size_t front = frontMatterIn(text); front > 0) {
            result.form.frontMatter = text.substr(0, front);
            text.erase(0, front);
            if (!result.form.frontMatter.ends_with('\n'))
                result.form.frontMatter += '\n';
            result.report.add(LossSeverity::Preserved, LossCode::MarkupAsText, u"front matter");
        }
        std::ranges::replace(text, '\f', ' ');
        result.document = Reader(text, blank_, load_, limits, cancel, result).read();
        // Whatever the file, nobody gets a document that breaks the rules of the model.
        if (const std::vector<Violation> violations = validate(result.document); !violations.empty())
            return Error{ErrorCode::InvalidArgument, "the file cannot be read as a document",
                         violations.front().message};
        return result;
    } catch (const MarkdownStopped& stopped) {
        return stopped.error;
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "open a Markdown file"};
    }
}

} // namespace de
