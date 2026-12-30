#pragma once

#include "core/commands/tables.h"
#include "support/boxes.h"
#include "support/build.h"
#include "support/layout.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Looks for the tables of random documents, the bad cases included: rows and headers that are higher than a
// page, columns narrower than a letter, margins wider than a cell.
namespace de::test {

// The blocks with a change to each table, `change(Table&)`, those in cells first. Blocks without a table stay
// the same objects, as do tables and rows that no change touches.
template <class Change> BlockList withTables(BlockList list, const Change& change) {
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Block child = list.at(i);
        if (const auto* table = std::get_if<Ref<Table>>(&child)) {
            Table copy = **table;
            for (Ref<Row>& row : copy.rows) {
                Row changed = *row;
                bool isChanged = false;
                for (Ref<Cell>& cell : changed.cells) {
                    Cell inner = *cell;
                    inner.children = withTables(cell->children, change);
                    bool isSame = inner.children.size() == cell->children.size();
                    for (std::size_t j = 0; isSame && j < inner.children.size(); ++j)
                        isSame = inner.children.at(j) == cell->children.at(j);
                    if (!isSame) {
                        cell = ref(std::move(inner));
                        isChanged = true;
                    }
                }
                if (isChanged)
                    row = ref(std::move(changed));
            }
            change(copy);
            const Table& old = **table;
            if (copy.props != old.props || copy.grid != old.grid || copy.rows != old.rows)
                list = list.replace(i, ref(std::move(copy)));
        } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&child)) {
            Wrapper copy = **wrapper;
            copy.children = withTables(copy.children, change);
            list = list.replace(i, ref(std::move(copy)));
        }
    }
    return list;
}

// Gives a table, one of its rows and some of its cells other looks.
inline void redressTable(Table& table, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const auto one = [&](std::initializer_list<double> values) {
        return pt(values.begin()[pick(values.size())]);
    };
    const auto border = [&]() -> std::optional<Border> {
        if (pick(3) == 0)
            return std::nullopt;
        constexpr BorderStyle styles[] = {BorderStyle::None, BorderStyle::Single, BorderStyle::Double};
        const auto width = static_cast<std::uint32_t>(8 * (1 + pick(3)));
        return Border{styles[pick(3)], width, 0, {false, pick(2) == 0 ? 0U : 0xFF0000U}};
    };
    const std::size_t kind = pick(6);
    if (kind == 0) {
        TableProps props = *table.props;
        props.fixedLayout = pick(2) == 0;
        props.alignment = static_cast<Alignment>(pick(3));
        props.indent = one({-5, 0, 8});
        props.rightToLeft = pick(4) == 0;
        if (pick(3) == 0)
            props.width = TableWidth{WidthKind::Percent, 2500};
        table.props = ref(props);
    } else if (kind == 1) {
        TableProps props = *table.props;
        props.borderTop = border();
        props.borderBottom = border();
        props.borderStart = props.borderEnd = border();
        props.borderInsideH = border();
        props.borderInsideV = border();
        table.props = ref(props);
    } else if (kind == 2) {
        TableProps props = *table.props;
        props.marginStart = one({0, 2, 40});
        props.marginEnd = one({0, 2, 40});
        props.marginTop = one({0, 3});
        props.marginBottom = one({0, 3, 90});
        table.props = ref(props);
    } else if (kind == 3) {
        for (Emu& width : table.grid)
            width = one({0, 1, 12, 30, 60});
    } else if (kind == 4) {
        // From the first row on, so that there are headers; sometimes all of them.
        std::size_t count = pick(4) == 0 ? table.rows.size() : 1 + pick(2);
        const std::size_t first = pick(2) == 0 ? 0 : pick(table.rows.size());
        const bool isHeader = pick(2) == 0;
        for (std::size_t i = first; i < table.rows.size() && count > 0; ++i, --count) {
            Row row = *table.rows[i];
            RowProps props = *row.props;
            if (isHeader) {
                props.repeatAsHeader = pick(4) != 0;
            } else {
                props.cantSplit = pick(2) == 0;
                props.height = one({0, 8, 25, 200});
                props.heightRule = static_cast<HeightRule>(pick(3));
            }
            row.props = ref(props);
            table.rows[i] = ref(row);
        }
    } else {
        Row row = *table.rows[pick(table.rows.size())];
        for (Ref<Row>& each : table.rows)
            if (each->id == row.id) {
                for (Ref<Cell>& cell : row.cells) {
                    if (pick(2) == 0)
                        continue;
                    Cell changed = *cell;
                    CellProps props = *changed.props;
                    props.borderTop = border();
                    props.borderBottom = border();
                    props.borderStart = border();
                    props.verticalAlignment = static_cast<VerticalAlignment>(pick(3));
                    if (pick(2) == 0)
                        props.shading = filled(0x202020);
                    if (pick(3) == 0)
                        props.width = TableWidth{WidthKind::Length, one({4, 30, 200})};
                    props.noWrap = pick(6) == 0;
                    changed.props = ref(props);
                    cell = ref(changed);
                }
                each = ref(row);
                break;
            }
    }
}

// Another change of a table: of its looks, of a row, the grid or what is merged, or of the order of its rows.
inline void changeTable(Table& table, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const std::size_t kind = pick(6), index = pick(table.rows.size());
    Row row = *table.rows[index];
    if (kind == 0) {
        redressTable(table, random);
        return;
    }
    if (kind == 1) {
        if (!table.grid.empty())
            table.grid[pick(table.grid.size())] = pt(static_cast<double>(pick(50)));
        return;
    }
    if (kind == 2) {
        if (pick(2) == 0)
            std::swap(table.rows[index], table.rows[pick(table.rows.size())]);
        else if (table.rows.size() > 1)
            table.rows.erase(table.rows.begin() + static_cast<std::ptrdiff_t>(index));
        return;
    }
    if (kind == 3 && !row.cells.empty()) {
        Ref<Cell>& cell = row.cells[pick(row.cells.size())];
        Cell changed = *cell;
        CellProps props = *changed.props;
        if (props.verticalMerge)
            props.verticalMerge.reset();
        else
            props.verticalMerge = VerticalMerge::Continue; // repairTable() finds where it starts
        changed.props = ref(props);
        cell = ref(changed);
    } else {
        RowProps props = *row.props;
        if (kind == 4) {
            props.repeatAsHeader = !props.repeatAsHeader.value_or(false);
        } else {
            props.height = pt(static_cast<double>(pick(60)));
            props.heightRule = static_cast<HeightRule>(pick(3));
            props.cantSplit = pick(2) == 0;
        }
        row.props = ref(props);
    }
    table.rows[index] = ref(row);
}

// The document with a change to one of its tables, which stays one that commands could make.
inline Document withChangedTable(const Document& document, std::mt19937& random) {
    std::vector<BlockId> tables;
    withTables(body(document), [&tables](const Table& table) { tables.push_back(table.id); });
    if (random() % 2 == 0) { // those in cells are many
        tables.clear();
        for (std::size_t i = 0; i < body(document).size(); ++i) {
            const Block child = body(document).at(i);
            if (const auto* table = std::get_if<Ref<Table>>(&child))
                tables.push_back((*table)->id);
        }
    }
    if (tables.empty())
        return document;
    const BlockId chosen = tables[random() % tables.size()];
    const BlockList list = withTables(body(document), [&](Table& table) {
        if (table.id == chosen && !table.rows.empty())
            changeTable(table, random);
    });
    return withBody(document, withTables(list, [](Table& table) { table = *repairTable(ref(table)); }));
}

// A table that goes over several pages, with text of different heights, often with a header and often with a
// column of merged cells. Some cells have a table of the same kind, up to four levels deep. The blocks get
// numbers from `id` on.
inline Table longTable(std::mt19937& random, std::uint64_t& id, int depth = 0) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    Table result;
    result.id = {id++};
    // redressTable() makes fitted columns of some: then a key can move all of the table.
    result.props = ref(only(&TableProps::fixedLayout, true));
    const std::size_t rows = depth > 0 ? 1 + pick(4) : 3 + pick(12), columns = 1 + pick(3), headers = pick(3);
    const std::size_t merged = pick(2) == 0 ? pick(columns) : columns, length = 2 + pick(3);
    result.grid.assign(columns, pt(30));
    for (std::size_t i = 0; i < rows; ++i) {
        Row row;
        row.id = {id++};
        if (i < headers)
            row.props = ref(only(&RowProps::repeatAsHeader, true));
        for (std::size_t j = 0; j < columns; ++j) {
            Cell cell;
            cell.id = {id++};
            if (j == merged)
                cell.props = ref(only(&CellProps::verticalMerge,
                                      i % length == 0 ? VerticalMerge::Start : VerticalMerge::Continue));
            std::u16string text;
            for (std::size_t lines = pick(4); lines > 0; --lines)
                text += u"ab\n";
            Paragraph inside = p(text + u"c d");
            inside.id = {id++};
            if (depth < 3 && pick(8) == 0)
                cell.children = BlockList(
                    std::vector<Block>{block(longTable(random, id, depth + 1)), block(std::move(inside))});
            else
                cell.children = blocks(std::move(inside));
            row.cells.push_back(ref(std::move(cell)));
        }
        result.rows.push_back(ref(std::move(row)));
    }
    return result;
}

// A table in which most cells are merged with those above, in each column for itself, with rows of any height
// that may not be split, headers that reach into the rows below, high text and tables of the same kind in
// cells.
inline Table mergedTable(std::mt19937& random, std::uint64_t& id, int depth = 0) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    Table result;
    result.id = {id++};
    TableProps props = only(&TableProps::fixedLayout, true);
    if (pick(2) == 0)
        props.borderTop = props.borderBottom = props.borderInsideH = props.borderInsideV =
            Border{BorderStyle::Single, static_cast<std::uint32_t>(4 + pick(60)), 0, {}};
    result.props = ref(props);
    const std::size_t rows = 1 + pick(depth > 0 ? 5 : 14), columns = 1 + pick(4), headers = pick(3);
    const std::size_t startsOneIn = 2 + pick(8);
    result.grid.assign(columns, pt(25));
    for (std::size_t i = 0; i < rows; ++i) {
        Row row;
        row.id = {id++};
        RowProps look;
        if (i < headers)
            look.repeatAsHeader = true;
        look.cantSplit = pick(3) == 0;
        if (pick(4) == 0) {
            look.height = pt(static_cast<double>(pick(90)));
            look.heightRule = pick(2) == 0 ? HeightRule::AtLeast : HeightRule::Exactly;
        }
        row.props = ref(look);
        for (std::size_t j = 0; j < columns; ++j) {
            Cell cell;
            cell.id = {id++};
            CellProps cellLook;
            if (j + 1 < columns && pick(8) == 0)
                cellLook.gridSpan = 2;
            cellLook.verticalMerge =
                i == 0 || pick(startsOneIn) == 0 ? VerticalMerge::Start : VerticalMerge::Continue;
            cellLook.verticalAlignment = static_cast<VerticalAlignment>(pick(3));
            if (pick(12) == 0)
                cellLook.marginTop = pt(static_cast<double>(pick(80)));
            cell.props = ref(cellLook);
            j += cellLook.gridSpan.value_or(1) - 1;
            std::u16string text;
            for (std::size_t lines = pick(4) == 0 ? pick(25) : pick(3); lines > 0; --lines)
                text += u"ab\n";
            Paragraph inside = p(text + u"c");
            inside.id = {id++};
            if (depth < 2 && pick(10) == 0)
                cell.children = BlockList(
                    std::vector<Block>{block(mergedTable(random, id, depth + 1)), block(std::move(inside))});
            else
                cell.children = blocks(std::move(inside));
            row.cells.push_back(ref(std::move(cell)));
        }
        result.rows.push_back(ref(std::move(row)));
    }
    return *repairTable(ref(result));
}

// A few of them, with paragraphs around them.
inline Document withMergedTables(const Document& document, std::mt19937& random) {
    std::uint64_t id = 4'000'000; // apart from those of headers
    std::vector<Block> added;
    for (std::size_t count = 1 + random() % 3; count > 0; --count) {
        added.push_back(block(mergedTable(random, id)));
        Paragraph behind = p(u"p");
        behind.id = {id++};
        added.push_back(block(std::move(behind)));
    }
    return withBody(document, body(document).insert(0, added));
}

// Changes the looks of all tables this often. `isLong`: also puts a long one at the start.
inline Document withTableLooks(Document document, std::mt19937& random, std::size_t changes,
                               bool isLong = false) {
    if (isLong) {
        Paragraph behind = p();
        std::uint64_t id = 2'000'000; // more than any other block has
        behind.id = {id++};
        document =
            withBody(document, body(document).insert(0, std::vector<Block>{block(longTable(random, id)),
                                                                           block(std::move(behind))}));
    }
    return withBody(document, withTables(body(document), [&](Table& table) {
                        for (std::size_t i = 0; i < changes && !table.rows.empty(); ++i)
                            redressTable(table, random);
                    }));
}

} // namespace de::test
