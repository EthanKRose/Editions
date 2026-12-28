#include "io/markdown/markdown_blocks.h"

#include "core/text/legal_text.h"
#include "io/base/unicode.h"
#include "io/markdown/markdown_names.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace de {

namespace {

constexpr std::uint32_t levels = 9;

template <class T> Ref<T> share(T value) { return std::make_shared<const T>(std::move(value)); }

AbstractNumbering definition(AbstractNumId id, bool isBulleted) {
    constexpr std::array<char16_t, 3> bullets{u'\u2022', u'\u25E6', u'\u25AA'};
    AbstractNumbering result;
    result.id = id;
    for (std::uint32_t i = 0; i < levels; ++i) {
        NumberingLevel level;
        level.level = i;
        level.format = isBulleted ? NumberFormat::Bullet : NumberFormat::Decimal;
        if (isBulleted)
            level.text = bullets[i % bullets.size()];
        else
            level.text = {u'%', static_cast<char16_t>(u'1' + i), u'.'};
        ParagraphProps indents;
        indents.indentStart = fromPoints(36) * (static_cast<Emu>(i) + 1);
        indents.indentFirstLine = -fromPoints(18);
        level.paragraph = share(std::move(indents));
        result.levels.push_back(std::move(level));
    }
    return result;
}

// Without its ID and name.
Style styleLike(std::u16string_view name) {
    Style style;
    style.quickStyle = true;
    if (name == codeName || name == pictureName) {
        style.kind = StyleKind::Character;
        RunProps run;
        if (name == codeName)
            run.fontAscii = run.fontHighAnsi = run.fontEastAsia = run.fontComplex = u"Courier New";
        else
            run.color = Color{false, 0x666666};
        run.noSpellCheck = true;
        style.run = share(std::move(run));
        return style;
    }
    style.basedOn = "Normal";
    ParagraphProps paragraph;
    if (name == quoteName) {
        paragraph.indentStart = fromPoints(36);
        style.paragraph = share(std::move(paragraph));
        return style;
    }
    if (name != codeBlockName) {
        style.basedOn = "HTMLPreformatted";
        style.custom = true;
        return style;
    }
    RunProps run;
    run.fontAscii = run.fontHighAnsi = run.fontEastAsia = run.fontComplex = u"Courier New";
    run.size = run.sizeComplex = fromPoints(10);
    run.noSpellCheck = true;
    style.run = share(std::move(run));
    return style;
}

StyleId idFor(std::u16string_view name) {
    const bool isLanguage = name.starts_with(languageName);
    std::string result = isLanguage ? "Code-" : "";
    for (const char each : toUtf8(isLanguage ? name.substr(languageName.size()) : name))
        if (each != ' ')
            result += each;
    return result;
}

} // namespace

MarkdownBlocks::MarkdownBlocks(const Document& blank, const Limits& limits)
    : blank_(blank), limits_(limits), styles_(*blank.styles) {}

BlockId MarkdownBlocks::nextId() {
    if (ids_ == limits_.document.blocks)
        throw MarkdownStopped{tooMany("paragraphs, tables, rows and cells", limits_.document.blocks)};
    return {++ids_};
}

void MarkdownBlocks::countInline() {
    if (++inlines_ > limits_.document.inlines)
        throw MarkdownStopped{tooMany("pieces of text", limits_.document.inlines)};
}

Ref<RunProps> MarkdownBlocks::propsOf(const MarkdownLook& look) {
    Ref<RunProps>& result = looks_[look.marks + (look.link ? 32U : 0U)];
    if (result)
        return result;
    RunProps props;
    if ((look.marks & MarkdownLook::Bold) != 0)
        props.bold = props.boldComplex = true;
    if ((look.marks & MarkdownLook::Italic) != 0)
        props.italic = props.italicComplex = true;
    if ((look.marks & MarkdownLook::Strike) != 0)
        props.strike = true;
    if ((look.marks & MarkdownLook::Picture) != 0)
        props.style = styleOf(pictureName);
    else if ((look.marks & MarkdownLook::Code) != 0)
        props.style = styleOf(codeName);
    else if (look.link)
        props.style = "Hyperlink";
    result = props == RunProps{} ? emptyOf<RunProps>() : share(props);
    return result;
}

void MarkdownBlocks::add(std::u16string_view text, const MarkdownLook& look) {
    if (text.empty())
        return;
    text_ += legalText(text);
    Run run;
    run.end = static_cast<std::uint32_t>(text_.size());
    run.props = propsOf(look);
    run.link = look.link;
    if (!runs_.empty() && sameAttributes(runs_.back(), run)) {
        runs_.back().end = run.end;
        return;
    }
    countInline();
    runs_.push_back(std::move(run));
}

void MarkdownBlocks::add(const Ref<Image>& image, const MarkdownLook& look) {
    countInline();
    add(u"x", look); // for its run
    text_.back() = objectCharacter;
    objects_.emplace_back(image);
}

Paragraph MarkdownBlocks::paragraph(const MarkdownShape& shape) {
    Ref<ParagraphProps>& props = shapes_[shape];
    if (!props) {
        ParagraphProps made;
        if (!shape.style.empty())
            made.style = shape.style;
        if (shape.list != NumId{}) {
            made.numbering = shape.list;
            made.numberingLevel = shape.level;
        }
        if (shape.indent > 0)
            made.indentStart = fromPoints(36) * static_cast<Emu>(shape.indent);
        if (shape.alignment != Alignment::Start)
            made.alignment = shape.alignment;
        if (shape.isLine)
            made.borderBottom = Border{BorderStyle::Single, 6, 0, {}};
        props = share(std::move(made));
    }
    Paragraph result;
    result.id = nextId();
    result.text = std::exchange(text_, {});
    result.runs = std::exchange(runs_, {});
    result.objects = std::exchange(objects_, {});
    result.props = props;
    return result;
}

void MarkdownBlocks::append(Block block) {
    lastCode_.clear();
    endsWithTable_ = std::holds_alternative<Ref<Table>>(block);
    blocks_.push_back(std::move(block));
}

void MarkdownBlocks::endParagraph(const MarkdownShape& shape) { append(share(paragraph(shape))); }

void MarkdownBlocks::endCode(const MarkdownShape& shape) {
    const bool isItem = shape.list != NumId{};
    Block code = share(paragraph(shape));
    if (!isItem && lastCode_ == shape.style)
        endParagraph({});
    append(std::move(code));
    lastCode_ = isItem ? StyleId() : shape.style;
}

void MarkdownBlocks::startTable(std::size_t columns) {
    if (columns > limits_.document.tableColumns)
        throw MarkdownStopped{tooMany("table columns", limits_.document.tableColumns)};
    if (endsWithTable_) // two that touch would become one in a .docx file
        endParagraph({});
    const SectionProps& page = *blank_.finalSection;
    const Emu width = page.pageWidth.value_or(0) - page.marginLeft.value_or(0) - page.marginRight.value_or(0);
    const Emu each = std::max<Emu>(width, fromPoints(72)) / static_cast<Emu>(columns);
    grid_.assign(columns, each);
    CellProps cell;
    cell.width = TableWidth{WidthKind::Length, each};
    cellProps_ = share(std::move(cell));
}

void MarkdownBlocks::endCell(const MarkdownShape& shape) {
    Cell cell;
    cell.id = nextId();
    cell.props = cellProps_;
    cell.children = BlockList(std::vector<Block>{share(paragraph(shape))});
    cells_.push_back(share(std::move(cell)));
}

void MarkdownBlocks::endRow(bool isHeader) {
    static const Ref<RowProps> header = [] {
        RowProps props;
        props.repeatAsHeader = true;
        return share(props);
    }();
    Row row;
    row.id = nextId();
    if (isHeader)
        row.props = header;
    row.cells = std::exchange(cells_, {});
    rows_.push_back(share(std::move(row)));
}

void MarkdownBlocks::endTable() {
    Table table;
    table.id = nextId();
    TableProps props;
    props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = props.borderInsideH =
        props.borderInsideV = Border{BorderStyle::Single, 4, 0, {}};
    table.props = share(props);
    table.grid = std::exchange(grid_, {});
    table.rows = std::exchange(rows_, {});
    append(share(std::move(table)));
}

NumId MarkdownBlocks::bullets() {
    constexpr AbstractNumId id{1};
    if (numbering_.findAbstract(id) == nullptr) {
        numbering_.abstracts.push_back(definition(id, true));
        numbering_.instances.push_back({NumId{numbering_.instances.size() + 1}, id, {}});
        bullets_ = numbering_.instances.back().id;
    }
    return bullets_;
}

NumId MarkdownBlocks::numbers(std::uint32_t level, std::uint32_t start) {
    constexpr AbstractNumId id{2};
    if (numbering_.findAbstract(id) == nullptr)
        numbering_.abstracts.push_back(definition(id, false));
    // Lists of one definition count on from one another without a start of their own.
    numbering_.instances.push_back({NumId{numbering_.instances.size() + 1}, id, {{level, start, {}}}});
    return numbering_.instances.back().id;
}

StyleId MarkdownBlocks::styleOf(std::u16string_view name) {
    if (const auto found = made_.find(name); found != made_.end())
        return found->second;
    if (name.starts_with(languageName))
        styleOf(codeBlockName);
    const StyleId id = idFor(name);
    if (!styles_.find(id)) {
        Style style = styleLike(name);
        style.id = id;
        style.name = name;
        styles_.styles.push_back(share(std::move(style)));
    }
    made_.emplace(name, id);
    return id;
}

Document MarkdownBlocks::finish() {
    if (blocks_.empty() || endsWithTable_)
        endParagraph({});
    Document result = blank_;
    Story body = *blank_.stories->body();
    body.blocks = BlockList(blocks_);
    result.stories = share(blank_.stories->with(body.id, share(body)));
    result.styles = share(std::move(styles_));
    result.numbering = share(std::move(numbering_));
    return result;
}

} // namespace de
