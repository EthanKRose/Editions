#include "core/base/document_limits.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>

namespace de {

namespace {

constexpr Emu wordsTextWidth = fromTwips(9360); // of a page about which nothing is said

// A length from a file, so that sums of a few cannot overflow and none is negative.
Emu sane(std::optional<Emu> length, Emu fallback) {
    return std::clamp<Emu>(length.value_or(fallback), 0, maxSaneWidth);
}

// How wide a line of text can be in the section, in every one of its columns.
Emu textWidth(const SectionProps& section) {
    const Emu margin = fromTwips(1440);
    Emu result = sane(section.pageWidth, fromTwips(12240)) - sane(section.marginLeft, margin) -
                 sane(section.marginRight, margin) - sane(section.gutter, 0);
    if (section.unequalColumns && !section.unequalColumns->empty()) {
        result = std::ranges::min(*section.unequalColumns, {}, &Column::width).width;
    } else if (const Emu count = std::clamp(section.columnCount.value_or(1), 1U, 1000U); count > 1) {
        result = (result - sane(section.columnSpacing, fromTwips(720)) * (count - 1)) / count;
    }
    return result > 0 ? sane(result, 0) : wordsTextWidth;
}

bool refersTo(const Paragraph& paragraph, StoryId note) {
    return std::ranges::any_of(paragraph.objects, [note](const InlineObject& object) {
        const auto* reference = std::get_if<Ref<NoteRef>>(&object);
        return reference && (*reference)->story == note;
    });
}

bool shows(const SectionProps& section, StoryId headerOrFooter) {
    const std::array all{section.headerDefault, section.headerFirst, section.headerEven,
                         section.footerDefault, section.footerFirst, section.footerEven};
    return std::ranges::find(all, std::optional(headerOrFooter)) != all.end();
}

// The section with the paragraph; for one in a note the section with the reference to that, and for one in a
// header or footer the first that names it. If nothing does, the last section.
const SectionProps& sectionOf(const Document& document, BlockId paragraph, StoryId story) {
    const SectionProps* result = nullptr;
    bool isInside = false; // whether the current section has the paragraph or the reference
    walk(document.stories->body()->blocks, [&](BlockId id, const Paragraph* each) {
        if (!each || result)
            return;
        isInside = isInside || id == paragraph || refersTo(*each, story);
        const Ref<SectionProps>& section = each->mark.sectionBreak;
        if (section && (isInside || shows(*section, story)))
            result = section.get();
    });
    return result ? *result : *document.finalSection;
}

} // namespace

TablePlace tablePlace(const BlockPath& path, std::size_t level) {
    while (level < path.levels.size() && !std::holds_alternative<Ref<Cell>>(path.levels[level].node))
        ++level;
    if (level == path.levels.size())
        return {};
    const Row& row = *std::get<Ref<Row>>(path.levels[level + 1].node);
    const Table& table = *std::get<Ref<Table>>(path.levels[level + 2].node);
    return {table.props, static_cast<std::uint32_t>(path.levels[level + 1].index),
            static_cast<std::uint32_t>(table.rows.size()),
            static_cast<std::uint32_t>(path.levels[level].index),
            static_cast<std::uint32_t>(row.cells.size())};
}

Emu availableWidth(const Document& document, const BlockPath& path, BlockId block, std::size_t level) {
    while (level < path.levels.size() && !std::holds_alternative<Ref<Cell>>(path.levels[level].node))
        ++level;
    if (level == path.levels.size())
        return textWidth(sectionOf(document, block, path.story->id));

    const Cell& cell = *std::get<Ref<Cell>>(path.levels[level].node);
    const Row& row = *std::get<Ref<Row>>(path.levels[level + 1].node);
    const Table& table = *std::get<Ref<Table>>(path.levels[level + 2].node);
    const Place place = placesOf(row)[path.levels[level].index];
    const ColumnWidths widths(table.grid);
    Emu result = widths.of(place.column, place.end());
    if (result == 0 || !widths.isUsable()) // as if all columns shared what is around the table
        result = availableWidth(document, path, block, level + 2) * static_cast<Emu>(place.span) /
                 static_cast<Emu>(widths.size());
    const CellProps look = StyleResolver().cell(document, cell.props, tablePlace(path, level));
    const Emu inside = result - sane(look.marginStart, 0) - sane(look.marginEnd, 0);
    return inside > 0 ? inside : result;
}

namespace {

Ref<Table> makeTable(std::size_t rows, const std::vector<Emu>& grid, IdSource& ids) {
    Table result;
    result.id = ids.next<BlockId>();
    result.grid = grid;
    // The default document has no table style with borders, and one of another document may look like
    // anything.
    TableProps props;
    props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = props.borderInsideH =
        props.borderInsideV = Border{BorderStyle::Single, 4, 0, {}};
    result.props = std::make_shared<const TableProps>(std::move(props));

    std::vector<Ref<CellProps>> looks; // shared by the cells of a column
    looks.reserve(grid.size());
    for (const Emu width : grid) {
        CellProps look;
        look.width = TableWidth{WidthKind::Length, width};
        looks.push_back(std::make_shared<const CellProps>(std::move(look)));
    }
    result.rows.reserve(rows);
    for (; rows > 0; --rows) {
        Row row;
        row.id = ids.next<BlockId>();
        row.cells.reserve(looks.size());
        for (const Ref<CellProps>& look : looks) {
            Cell cell;
            cell.id = ids.next<BlockId>();
            cell.props = look;
            Paragraph paragraph;
            paragraph.id = ids.next<BlockId>();
            cell.children =
                BlockList(std::vector<Block>{std::make_shared<const Paragraph>(std::move(paragraph))});
            row.cells.push_back(std::make_shared<const Cell>(std::move(cell)));
        }
        result.rows.push_back(std::make_shared<const Row>(std::move(row)));
    }
    return std::make_shared<const Table>(std::move(result));
}

Error exceeds(const std::string& limit, std::size_t most) {
    return {ErrorCode::LimitExceeded, limit + ": at most " + std::to_string(most), "insert a table"};
}

} // namespace

Result<Transaction> insertTable(const EditContext& context, std::size_t rows, std::size_t columns) {
    constexpr DocumentLimits limits;
    if (rows == 0 || columns == 0)
        return Error{ErrorCode::InvalidArgument, "a table needs at least one row and one column",
                     "insert a table"};
    if (columns > limits.tableColumns)
        return exceeds("table columns", limits.tableColumns);
    if (rows > maxNewTableCells / columns)
        return exceeds("cells of a new table", maxNewTableCells);
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    const auto& [from, to] = *range;

    Draft draft = withoutRange(context.document, *range, true, context.tracking);
    const Position caret = draft.caret();
    // As for a paste: a control of which all text is selected is to be filled in, not replaced.
    if (from.block == to.block ? isInControl(context.document, from.block, from.offset, to.offset)
                               : isInControl(draft.document(), caret.block, caret.offset, caret.offset))
        return Error{ErrorCode::InvalidArgument, "a table cannot be inside an inline content control",
                     "insert a table"};
    const std::optional<BlockPath> path = findNode(draft.document(), caret.block);
    if (!path)
        return Transaction{};
    Revisions revisions(context);
    std::optional<Draft> marked;
    std::optional<BlockPath> place; // where the table goes with tracking on
    if (revisions.isOn()) {
        marked = revisions.withMarks(*range, true, draft);
        place = findNode(marked->document(), marked->caret().block);
    }
    if (nestingOf(place ? *place : *path) >= limits.blockNesting)
        return exceeds("nesting of tables, content controls and contents lists", limits.blockNesting);

    const Emu width =
        std::max(availableWidth(draft.document(), *path, caret.block), static_cast<Emu>(columns));
    const Ref<Table> table = makeTable(rows, equalParts(width, columns), context.ids);
    // Tables that touch would become one in a file, and a contents list starts with a paragraph.
    const std::size_t index = path->levels.front().index;
    const bool isBehindTable =
        index > 0 && std::holds_alternative<Ref<Table>>(path->siblings()->at(index - 1));
    if (marked) {
        const Ref<Paragraph> like = findParagraph(draft.document(), caret.block);
        draft = *std::move(marked);
        revisions.insertBlocks(draft, *like, {revisions.inserted(table)}, false, true, context.ids);
    } else {
        insertBlocks(draft, {table}, context.ids, isBehindTable || !mayGoFromStart(*path, table));
    }
    draft.moveCaret(startOf(table).value_or(caret));
    return draft.finish(UndoLabel::InsertTable);
}

} // namespace de
