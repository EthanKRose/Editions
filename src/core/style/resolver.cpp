#include "core/style/resolver.h"

#include "core/style/list_level.h"
#include "core/style/overlay.h"

#include <algorithm>
#include <optional>
#include <string_view>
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
    v.keepWithNext = v.keepLinesTogether = v.pageBreakBefore = v.widowControl = false;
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
std::vector<const Style*> chain(const StyleSheet& sheet, const std::optional<StyleId>& id, StyleKind kind) {
    const auto find = [&](std::string_view wanted) -> const Style* {
        const Ref<Style> found = sheet.find(wanted); // the sheet keeps it alive
        return found && found->kind == kind ? found.get() : nullptr;
    };
    const Style* at = id ? find(*id) : nullptr;
    if (!at) {
        const auto fallback = std::ranges::find_if(sheet.styles, [kind](const Ref<Style>& style) {
            return style && style->kind == kind && style->isDefault;
        });
        if (fallback != sheet.styles.end())
            at = fallback->get();
    }
    std::vector<const Style*> result;
    while (at && result.size() < maxChain && std::ranges::find(result, at) == result.end()) {
        result.push_back(at);
        at = at->basedOn ? find(*at->basedOn) : nullptr;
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
    std::vector<const Style*> styles;
    std::uint32_t parts = 0;

    // Calls visit(style or part) from the weakest to the strongest.
    template <class Visit> void forEach(const Visit& visit) const {
        for (const Style* style : styles)
            visit(*style);
        for (const TablePart wanted : precedence)
            if ((parts & bit(wanted)) != 0)
                for (const Style* style : styles)
                    for (const TablePartStyle& part : style->parts)
                        if (part.part == wanted)
                            visit(part);
    }
};

TableLayer tableLayer(const StyleSheet& sheet, const TablePlace& place) {
    TableLayer layer;
    if (!place.table)
        return layer;
    layer.styles = chain(sheet, place.table->style, StyleKind::Table);
    layer.parts = partsAt(effectiveTable(layer.styles, *place.table), place);
    return layer;
}

// ---- Paragraphs and runs ---------------------------------------------------------------------------------

// The level of this list that is tied to the style, or 0.
std::uint32_t levelOfStyle(const Numbering& numbering, const StyleSheet& sheet, NumId list,
                           const StyleId& style) {
    for (std::uint32_t level = 0; level <= maxListLevel; ++level) {
        const std::optional<ListLevel> found = findListLevel(numbering, sheet, list, level);
        if (found && found->level && found->level->paragraphStyle == style)
            return level;
    }
    return 0;
}

ParagraphProps effectiveParagraph(const Document& document, const ParagraphProps& direct,
                                  const TablePlace& place) {
    const StyleSheet& sheet = sheetOf(document);
    const std::vector<const Style*> styles = chain(sheet, direct.style, StyleKind::Paragraph);

    // Every layer below the numbering level, from the weakest. `owner` is set for a paragraph style.
    struct Layer {
        const ParagraphProps* props;
        const Style* owner;
    };
    std::vector<Layer> layers{{&valueOf(sheet.defaultParagraph), nullptr}};
    tableLayer(sheet, place).forEach([&](const auto& each) {
        layers.push_back({&valueOf(each.paragraph), nullptr});
    });
    for (const Style* style : styles)
        layers.push_back({&valueOf(style->paragraph), style});
    layers.push_back({&direct, nullptr});

    // The strongest layer that names a list, and the strongest level given. If a style names the list, a
    // level from below it is one for some other list: only that style and the layers above it count.
    std::size_t naming = layers.size();
    std::optional<std::uint32_t> level;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (layers[i].props->numbering) {
            naming = i;
            if (layers[i].owner)
                level.reset();
        }
        if (layers[i].props->numberingLevel)
            level = layers[i].props->numberingLevel;
    }

    NumId list = naming < layers.size() ? layers[naming].props->numbering.value_or(NumId{}) : NumId{};
    if (!level && naming < layers.size() && layers[naming].owner)
        level = levelOfStyle(numberingOf(document), sheet, list, layers[naming].owner->id);
    const std::uint32_t at = std::min(level.value_or(0), maxListLevel);
    const std::optional<ListLevel> found = findListLevel(numberingOf(document), sheet, list, at);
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
RunProps effectiveRun(const Document& document, const ParagraphProps& paragraph, const RunProps& direct,
                      const TablePlace& place, RunProps level = {}) {
    const StyleSheet& sheet = sheetOf(document);
    const RunProps& defaults = valueOf(sheet.defaultRun);
    const std::vector<const Style*> characters = chain(sheet, direct.style, StyleKind::Character);

    RunProps table, paragraphStyles, characterStyles;
    tableLayer(sheet, place).forEach([&](const auto& each) { overlay(table, valueOf(each.run)); });
    for (const Style* style : chain(sheet, paragraph.style, StyleKind::Paragraph))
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

void StyleResolver::use(const Document& document) {
    if (styles_ != document.styles || numbering_ != document.numbering || cache_.size() >= maxCached) {
        cache_.clear();
        styles_ = document.styles;
        numbering_ = document.numbering;
    }
}

Ref<ParagraphProps> StyleResolver::paragraph(const Document& document, const Ref<ParagraphProps>& direct,
                                             const TablePlace& place) {
    use(document);
    const std::uint32_t parts = tableLayer(sheetOf(document), place).parts;
    // A run has a run object as its first key and a paragraph has none, so the two never meet.
    const Key key{{0, address(direct.get()), address(place.table.get())}, parts};
    if (const auto found = cache_.find(key); found != cache_.end())
        return std::static_pointer_cast<const ParagraphProps>(found->second.result);
    auto result =
        std::make_shared<const ParagraphProps>(effectiveParagraph(document, valueOf(direct), place));
    cache_.emplace(key, Entry{{nullptr, direct, place.table}, result});
    return result;
}

Ref<RunProps> StyleResolver::run(const Document& document, const Ref<ParagraphProps>& paragraph,
                                 const Ref<RunProps>& direct, const TablePlace& place) {
    use(document);
    const Ref<RunProps>& own = direct ? direct : emptyOf<RunProps>();
    const std::uint32_t parts = tableLayer(sheetOf(document), place).parts;
    const Key key{{address(own.get()), address(paragraph.get()), address(place.table.get())}, parts};
    if (const auto found = cache_.find(key); found != cache_.end())
        return std::static_pointer_cast<const RunProps>(found->second.result);
    auto result = std::make_shared<const RunProps>(effectiveRun(document, valueOf(paragraph), *own, place));
    cache_.emplace(key, Entry{{own, paragraph, place.table}, result});
    return result;
}

Ref<RunProps> StyleResolver::label(const Document& document, const Ref<ParagraphProps>& paragraph,
                                   const Ref<RunProps>& mark, const TablePlace& place) {
    const Ref<ParagraphProps> props = this->paragraph(document, paragraph, place);
    const std::optional<ListLevel> found =
        findListLevel(numberingOf(document), sheetOf(document), props->numbering.value_or(NumId{}),
                      props->numberingLevel.value_or(0));
    Ref<RunProps> plain = run(document, paragraph, mark, place);
    if (!found || !found->level)
        return plain;

    const RunProps& own = valueOf(found->level->run);
    RunProps result = *plain;
    const Ref<Style> named = own.style ? sheetOf(document).find(*own.style) : nullptr;
    // An unknown style stands for the default one, which the mark has already: it is not applied twice.
    if (named && named->kind == StyleKind::Character) {
        RunProps styled;
        for (const Style* style : chain(sheetOf(document), own.style, StyleKind::Character))
            overlay(styled, valueOf(style->run));
        result = effectiveRun(document, valueOf(paragraph), valueOf(mark), place, std::move(styled));
    }
    const std::optional<StyleId> character = result.style;
    overlay(result, own);
    result.style = character;
    return std::make_shared<const RunProps>(std::move(result));
}

TableProps StyleResolver::table(const Document& document, const Ref<TableProps>& direct) const {
    const TableProps& own = valueOf(direct);
    return effectiveTable(chain(sheetOf(document), own.style, StyleKind::Table), own);
}

RowProps StyleResolver::row(const Document& document, const Ref<RowProps>& direct,
                            const TablePlace& place) const {
    RowProps result = builtInRow();
    tableLayer(sheetOf(document), place).forEach([&](const auto& each) {
        overlay(result, valueOf(each.row));
    });
    overlay(result, valueOf(direct));
    return result;
}

CellProps StyleResolver::cell(const Document& document, const Ref<CellProps>& direct,
                              const TablePlace& place) const {
    CellProps styled;
    tableLayer(sheetOf(document), place).forEach([&](const auto& each) {
        overlay(styled, valueOf(each.cell));
    });
    CellProps result = builtInCell(table(document, place.table));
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
