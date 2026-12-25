#include "core/style/resolver.h"

#include "core/style/list_level.h"
#include "core/style/overlay.h"
#include "core/style/style_index.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace de {

namespace {

// ---- Built-in fallbacks ----------------------------------------------------------------------------------
// What applies when neither the document nor a style says anything: the .docx defaults, and Times New Roman
// 10 pt as Word has it without a style sheet. Empty strings mean "not stated".

RunProps builtInRun() {
    RunProps v;
    v.style = StyleId{};
    v.fontAscii = v.fontHighAnsi = v.fontEastAsia = v.fontComplex = u"Times New Roman";
    v.size = v.sizeComplex = fromPoints(10);
    v.bold = v.boldComplex = v.italic = v.italicComplex = false;
    v.caps = v.smallCaps = v.strike = v.doubleStrike = v.hidden = false;
    v.underline = Underline{UnderlineStyle::None, {}};
    v.color = Color{};
    v.highlight = Highlight::None;
    v.shading = Shading{};
    v.verticalPosition = VerticalPosition::Baseline;
    v.raise = v.letterSpacing = v.kerningFrom = Emu{0};
    v.scalePercent = 100U;
    v.rightToLeft = v.noSpellCheck = false;
    v.language = v.languageEastAsia = v.languageComplex = std::string{};
    return v;
}

ParagraphProps builtInParagraph() {
    ParagraphProps v;
    v.style = StyleId{};
    v.alignment = Alignment::Start;
    v.indentStart = v.indentEnd = v.indentFirstLine = v.spaceBefore = v.spaceAfter = Emu{0};
    v.spaceBeforeAuto = v.spaceAfterAuto = v.contextualSpacing = false;
    v.lineSpacing = LineSpacing{};
    v.keepWithNext = v.keepLinesTogether = v.pageBreakBefore = false;
    v.widowControl = true; // in the format, on if nothing says anything
    v.tabs = std::vector<TabStop>{};
    v.numbering = NumId{};
    v.numberingLevel = 0U;
    v.outlineLevel = 9U; // body text
    v.borderTop = v.borderBottom = v.borderStart = v.borderEnd = v.borderBetween = Border{};
    v.shading = Shading{};
    v.rightToLeft = false;
    return v;
}

TableProps builtInTable() {
    TableProps v;
    v.style = StyleId{};
    v.width = TableWidth{};
    v.alignment = Alignment::Start;
    v.indent = v.marginTop = v.marginBottom = v.cellSpacing = Emu{0};
    v.marginStart = v.marginEnd = fromTwips(108); // Word's 0.19 cm
    v.fixedLayout = v.rightToLeft = false;
    v.borderTop = v.borderBottom = v.borderStart = v.borderEnd = Border{};
    v.borderInsideH = v.borderInsideV = Border{};
    v.shading = Shading{};
    v.look = TableLook{};
    v.rowBandSize = v.columnBandSize = 1U;
    return v;
}

RowProps builtInRow() {
    RowProps v;
    v.gridBefore = v.gridAfter = 0U;
    v.widthBefore = v.widthAfter = TableWidth{};
    v.height = Emu{0};
    v.heightRule = HeightRule::Auto;
    v.cantSplit = v.repeatAsHeader = false;
    v.alignment = Alignment::Start;
    return v;
}

// Margins and shading come from the table. Borders and verticalMerge stay empty (see StyleResolver).
CellProps builtInCell(const TableProps& table) {
    CellProps v;
    v.gridSpan = 1U;
    v.width = TableWidth{};
    v.marginTop = table.marginTop;
    v.marginBottom = table.marginBottom;
    v.marginStart = table.marginStart;
    v.marginEnd = table.marginEnd;
    v.shading = table.shading;
    v.verticalAlignment = VerticalAlignment::Top;
    v.noWrap = false;
    return v;
}

// ---- Style chains ----------------------------------------------------------------------------------------

constexpr std::size_t maxChain = 64;

// The sheet and numbering of a document; a null pointer counts as an empty one.
const StyleSheet& sheetOf(const Document& document) {
    return document.styles ? *document.styles : *emptyOf<StyleSheet>();
}
const Numbering& numberingOf(const Document& document) {
    return document.numbering ? *document.numbering : *emptyOf<Numbering>();
}
template <class P> const P& valueOf(const Ref<P>& props) { return props ? *props : *emptyOf<P>(); }

// The styles that apply for this ID, the base first. An unknown ID, or one of another kind, stands for the
// default style of the kind. The chain ends before a style that is missing, of another kind or already in it.
std::vector<const Style*> chain(const StyleIndex& styles, const std::optional<StyleId>& id, StyleKind kind) {
    const Style* at = id ? styles.find(*id, kind) : nullptr;
    if (!at)
        at = styles.fallback(kind);
    std::vector<const Style*> result;
    while (at && result.size() < maxChain && std::ranges::find(result, at) == result.end()) {
        result.push_back(at);
        at = at->basedOn ? styles.find(*at->basedOn, kind) : nullptr;
    }
    std::ranges::reverse(result);
    return result;
}

StyleId lastId(const std::vector<const Style*>& styles) {
    return styles.empty() ? StyleId{} : styles.back()->id;
}

// ---- Table styles ----------------------------------------------------------------------------------------

constexpr std::uint32_t bit(TablePart part) { return 1U << static_cast<unsigned>(part); }

// The parts of a table style from the weakest to the strongest.
constexpr TablePart precedence[] = {
    TablePart::WholeTable,     TablePart::OddColumns,  TablePart::EvenColumns,  TablePart::OddRows,
    TablePart::EvenRows,       TablePart::FirstColumn, TablePart::LastColumn,   TablePart::FirstRow,
    TablePart::LastRow,        TablePart::TopLeftCell, TablePart::TopRightCell, TablePart::BottomLeftCell,
    TablePart::BottomRightCell};

// The table's direct properties over those of its style chain and the built-in ones.
TableProps effectiveTable(const std::vector<const Style*>& styles, const TableProps& direct) {
    TableProps result = builtInTable();
    for (const Style* style : styles)
        overlay(result, valueOf(style->table));
    for (const Style* style : styles)
        for (const TablePartStyle& part : style->parts)
            if (part.part == TablePart::WholeTable)
                overlay(result, valueOf(part.table));
    overlay(result, direct);
    result.style = lastId(styles);
    return result;
}

// Which parts apply where the place is, one bit each.
std::uint32_t partsAt(const TableProps& table, const TablePlace& place) {
    const TableLook look = table.look.value_or(TableLook{});
    const bool top = look.firstRow && place.row == 0;
    const bool bottom = look.lastRow && place.row + 1 == place.rows;
    const bool left = look.firstColumn && place.column == 0;
    const bool right = look.lastColumn && place.column + 1 == place.columns;

    std::uint32_t parts = bit(TablePart::WholeTable);
    const auto add = [&parts](bool applies, TablePart part) { parts |= applies ? bit(part) : 0U; };
    // Bands alternate, counted from after the first row or column; the first and last ones are not banded.
    const auto band = [&](std::uint32_t index, std::uint32_t size, bool skipFirst, TablePart odd,
                          TablePart even) {
        const std::uint32_t from = index - (skipFirst && index > 0 ? 1 : 0);
        add(true, from / std::max(size, 1U) % 2 == 0 ? odd : even);
    };
    if (look.rowBands && !top && !bottom)
        band(place.row, table.rowBandSize.value_or(1), look.firstRow, TablePart::OddRows,
             TablePart::EvenRows);
    if (look.columnBands && !left && !right)
        band(place.column, table.columnBandSize.value_or(1), look.firstColumn, TablePart::OddColumns,
             TablePart::EvenColumns);
    add(top, TablePart::FirstRow);
    add(bottom, TablePart::LastRow);
    add(left, TablePart::FirstColumn);
    add(right, TablePart::LastColumn);
    add(top && left, TablePart::TopLeftCell);
    add(top && right, TablePart::TopRightCell);
    add(bottom && left, TablePart::BottomLeftCell);
    add(bottom && right, TablePart::BottomRightCell);
    return parts;
}

// What the table style says at one place: each style's own properties, then the parts that apply.
struct TableLayer {
    const std::vector<const Style*>* styles = nullptr; // null: not in a table
    std::uint32_t parts = 0;

    // Calls visit(style or part) from the weakest to the strongest.
    template <class Visit> void forEach(const Visit& visit) const {
        if (!styles)
            return;
        for (const Style* style : *styles)
            visit(*style);
        for (const TablePart wanted : precedence)
            if ((parts & bit(wanted)) != 0)
                for (const Style* style : *styles)
                    for (const TablePartStyle& part : style->parts)
                        if (part.part == wanted)
                            visit(part);
    }
};

// ---- Paragraphs and runs ---------------------------------------------------------------------------------

// The level of this list that is tied to the style, or 0.
std::uint32_t levelOfStyle(ListLevels& lists, NumId list, const StyleId& style) {
    for (std::uint32_t level = 0; level <= maxListLevel; ++level) {
        const ListLevel* found = lists.find(list, level);
        if (found && found->level && found->level->paragraphStyle == style)
            return level;
    }
    return 0;
}

ParagraphProps effectiveParagraph(const StyleSheet& sheet, const StyleIndex& index, ListLevels& lists,
                                  const ParagraphProps& direct, const TableLayer& inTable) {
    const std::vector<const Style*> styles = chain(index, direct.style, StyleKind::Paragraph);

    // Every layer below the numbering level, from the weakest. `owner` is set for a paragraph style.
    struct Layer {
        const ParagraphProps* props;
        const Style* owner;
    };
    std::vector<Layer> layers{{&valueOf(sheet.defaultParagraph), nullptr}};
    inTable.forEach([&](const auto& each) { layers.push_back({&valueOf(each.paragraph), nullptr}); });
    for (const Style* style : styles)
        layers.push_back({&valueOf(style->paragraph), style});
    layers.push_back({&direct, nullptr});

    // The strongest layer that names a list, and the strongest level given. If a style names the list, a
    // level from below it is one for some other list: only that style and the layers above it count.
    std::size_t naming = layers.size();
    for (std::size_t i = 0; i < layers.size(); ++i)
        if (layers[i].props->numbering)
            naming = i;
    std::optional<std::uint32_t> level;
    for (std::size_t i = naming < layers.size() && layers[naming].owner ? naming : 0; i < layers.size(); ++i)
        if (layers[i].props->numberingLevel)
            level = layers[i].props->numberingLevel;

    NumId list = naming < layers.size() ? layers[naming].props->numbering.value_or(NumId{}) : NumId{};
    if (!level && naming < layers.size() && layers[naming].owner)
        level = levelOfStyle(lists, list, layers[naming].owner->id);
    const std::uint32_t at = std::min(level.value_or(0), maxListLevel);
    const ListLevel* found = lists.find(list, at);
    if (!found)
        list = {};

    ParagraphProps result = builtInParagraph();
    for (std::size_t i = 0; i < layers.size(); ++i) {
        // The level's properties sit directly below the layer that names the list.
        if (i == naming && found && found->level)
            overlay(result, valueOf(found->level->paragraph));
        overlay(result, *layers[i].props);
    }
    result.style = lastId(styles);
    result.numbering = list;
    result.numberingLevel = list == NumId{} ? 0U : at;
    return result;
}

constexpr std::optional<bool> RunProps::* toggles[] = {
    &RunProps::bold, &RunProps::boldComplex, &RunProps::italic, &RunProps::italicComplex,
    &RunProps::caps, &RunProps::smallCaps,   &RunProps::strike, &RunProps::hidden};

// `level` is what the character style of a list level says, when the run is a label: its toggles count like
// those of any character style, its other values beat the direct formatting of the paragraph mark.
RunProps effectiveRun(const StyleSheet& sheet, const StyleIndex& index, const ParagraphProps& paragraph,
                      const RunProps& direct, const TableLayer& inTable, RunProps level = {}) {
    const RunProps& defaults = valueOf(sheet.defaultRun);
    const std::vector<const Style*> characters = chain(index, direct.style, StyleKind::Character);

    RunProps table, paragraphStyles, characterStyles;
    inTable.forEach([&](const auto& each) { overlay(table, valueOf(each.run)); });
    for (const Style* style : chain(index, paragraph.style, StyleKind::Paragraph))
        overlay(paragraphStyles, valueOf(style->run));
    for (const Style* style : characters)
        overlay(characterStyles, valueOf(style->run));

    RunProps result = builtInRun();
    overlay(result, defaults);
    overlay(result, table);
    overlay(result, paragraphStyles);
    overlay(result, characterStyles);
    for (const auto toggle : toggles) {
        const bool combined = (table.*toggle).value_or(false) != (paragraphStyles.*toggle).value_or(false);
        const bool character = (characterStyles.*toggle).value_or(false) != (level.*toggle).value_or(false);
        result.*toggle = (defaults.*toggle).value_or(false) || combined != character;
        (level.*toggle).reset();
    }
    overlay(result, direct);
    overlay(result, level);
    result.style = lastId(characters);
    return result;
}

std::uintptr_t address(const void* object) { return reinterpret_cast<std::uintptr_t>(object); }

} // namespace

// ---- StyleResolver ---------------------------------------------------------------------------------------

// Never copied or moved: `lists` points at `styles`.
struct StyleResolver::Remembered {
    Remembered(const StyleSheet& sheet, const Numbering& numbering)
        : styles(sheet), lists(numbering, styles) {}

    struct Table {
        Ref<TableProps> held;
        std::vector<const Style*> styles;
        TableProps effective; // with the look and band sizes
    };

    // What a table's direct properties say, worked out once for each property object.
    const Table& table(const Ref<TableProps>& direct) {
        const auto [entry, added] = tables.try_emplace(address(direct.get()));
        if (added) {
            entry->second.held = direct;
            entry->second.styles = chain(styles, valueOf(direct).style, StyleKind::Table);
            entry->second.effective = effectiveTable(entry->second.styles, valueOf(direct));
        }
        return entry->second;
    }

    TableLayer layer(const TablePlace& place) {
        if (!place.table)
            return {};
        const Table& found = table(place.table);
        return {&found.styles, partsAt(found.effective, place)};
    }

    StyleIndex styles;
    ListLevels lists;
    std::map<std::uintptr_t, Table> tables; // by address
};

StyleResolver::StyleResolver() = default;
StyleResolver::~StyleResolver() = default;
StyleResolver::StyleResolver(StyleResolver&&) noexcept = default;
StyleResolver& StyleResolver::operator=(StyleResolver&&) noexcept = default;

std::size_t StyleResolver::cached() const {
    return cache_.size() + (remembered_ ? remembered_->tables.size() : 0);
}

void StyleResolver::use(const Document& document) {
    if (!remembered_ || styles_ != document.styles || numbering_ != document.numbering) {
        cache_.clear();
        remembered_ = std::make_unique<Remembered>(sheetOf(document), numberingOf(document));
        styles_ = document.styles;
        numbering_ = document.numbering;
    } else if (cached() + 2 > maxCached) { // one call adds at most a table and a result
        cache_.clear();
        remembered_->tables.clear();
    }
}

Ref<ParagraphProps> StyleResolver::paragraph(const Document& document, const Ref<ParagraphProps>& direct,
                                             const TablePlace& place) {
    use(document);
    const TableLayer inTable = remembered_->layer(place);
    // A run has a run object as its first key and a paragraph has none, so the two never meet.
    const Key key{{0, address(direct.get()), address(place.table.get())}, inTable.parts};
    if (const auto found = cache_.find(key); found != cache_.end())
        return std::static_pointer_cast<const ParagraphProps>(found->second.result);
    auto result = std::make_shared<const ParagraphProps>(effectiveParagraph(
        sheetOf(document), remembered_->styles, remembered_->lists, valueOf(direct), inTable));
    cache_.emplace(key, Entry{{nullptr, direct, place.table}, result});
    return result;
}

Ref<RunProps> StyleResolver::run(const Document& document, const Ref<ParagraphProps>& paragraph,
                                 const Ref<RunProps>& direct, const TablePlace& place) {
    use(document);
    const Ref<RunProps>& own = direct ? direct : emptyOf<RunProps>();
    const TableLayer inTable = remembered_->layer(place);
    const Key key{{address(own.get()), address(paragraph.get()), address(place.table.get())}, inTable.parts};
    if (const auto found = cache_.find(key); found != cache_.end())
        return std::static_pointer_cast<const RunProps>(found->second.result);
    auto result = std::make_shared<const RunProps>(
        effectiveRun(sheetOf(document), remembered_->styles, valueOf(paragraph), *own, inTable));
    cache_.emplace(key, Entry{{own, paragraph, place.table}, result});
    return result;
}

Ref<RunProps> StyleResolver::label(const Document& document, const Ref<ParagraphProps>& paragraph,
                                   const Ref<RunProps>& mark, const TablePlace& place) {
    const Ref<ParagraphProps> props = this->paragraph(document, paragraph, place);
    Ref<RunProps> plain = run(document, paragraph, mark, place);
    const ListLevel* found =
        remembered_->lists.find(props->numbering.value_or(NumId{}), props->numberingLevel.value_or(0));
    if (!found || !found->level)
        return plain;

    const RunProps& own = valueOf(found->level->run);
    RunProps result = *plain;
    // An unknown style stands for the default one, which the mark has already: it is not applied twice.
    if (own.style && remembered_->styles.find(*own.style, StyleKind::Character)) {
        RunProps styled;
        for (const Style* style : chain(remembered_->styles, own.style, StyleKind::Character))
            overlay(styled, valueOf(style->run));
        result = effectiveRun(sheetOf(document), remembered_->styles, valueOf(paragraph), valueOf(mark),
                              remembered_->layer(place), std::move(styled));
    }
    const std::optional<StyleId> character = result.style;
    overlay(result, own);
    result.style = character;
    return std::make_shared<const RunProps>(std::move(result));
}

TableProps StyleResolver::table(const Document& document, const Ref<TableProps>& direct) {
    use(document);
    return remembered_->table(direct).effective;
}

RowProps StyleResolver::row(const Document& document, const Ref<RowProps>& direct, const TablePlace& place) {
    use(document);
    RowProps result = builtInRow();
    remembered_->layer(place).forEach([&](const auto& each) { overlay(result, valueOf(each.row)); });
    overlay(result, valueOf(direct));
    return result;
}

CellProps StyleResolver::cell(const Document& document, const Ref<CellProps>& direct,
                              const TablePlace& place) {
    use(document);
    CellProps styled;
    remembered_->layer(place).forEach([&](const auto& each) { overlay(styled, valueOf(each.cell)); });
    // Without a table this is the default table style's.
    CellProps result = builtInCell(remembered_->table(place.table).effective);
    // The table's own margins are direct formatting, so they beat the margins of the style's cells.
    const TableProps& own = valueOf(place.table);
    for (const auto& [cellMargin, tableMargin] :
         {std::pair{&CellProps::marginTop, &TableProps::marginTop},
          std::pair{&CellProps::marginBottom, &TableProps::marginBottom},
          std::pair{&CellProps::marginStart, &TableProps::marginStart},
          std::pair{&CellProps::marginEnd, &TableProps::marginEnd}})
        if (own.*tableMargin)
            (styled.*cellMargin).reset();
    overlay(result, styled);
    overlay(result, valueOf(direct));
    return result;
}

} // namespace de
