// The part of TableFlow that says what rows look like and how wide their columns are, before any text is
// placed.

#include "layout/empty_page.h"
#include "layout/table_flow.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

namespace de {

namespace {

std::uint32_t sizeOf(const std::vector<Ref<Row>>& rows) { return static_cast<std::uint32_t>(rows.size()); }

// What an opaque block in a cell asks for: enough to be seen.
constexpr Emu boxWidth = fromPoints(72);

} // namespace

// ---- What rows look like ----

Ref<RowEntry> TableFlow::entryOf(const Table& table, std::uint32_t row) {
    const Ref<Row>& node = table.rows[row];
    Ref<RowEntry> known = cache_.rows().find(*node);
    const std::uint32_t rows = sizeOf(table.rows);
    if (known && known->table == table.props && known->styles == state_.document.styles &&
        known->index == row && known->rows == rows)
        return known;
    RowEntry entry;
    entry.row = node;
    entry.table = table.props;
    entry.styles = state_.document.styles;
    entry.index = row;
    entry.rows = rows;
    RowLook look;
    TablePlace place{table.props, row, rows, 0, static_cast<std::uint32_t>(node->cells.size())};
    look.props = cache_.resolver().row(state_.document, node->props, place);
    look.places = placesOf(*node);
    look.cells.reserve(node->cells.size());
    for (; place.column < place.columns; ++place.column)
        look.cells.push_back(
            cache_.resolver().cell(state_.document, node->cells[place.column]->props, place));
    entry.look = std::make_shared<const RowLook>(std::move(look));
    known = std::make_shared<const RowEntry>(std::move(entry));
    cache_.rows().put(known);
    return known;
}

Ref<RowLook> TableFlow::lookOf(const Table& table, std::uint32_t row) { return entryOf(table, row)->look; }

RowPair TableFlow::pairOf(const Table& table, std::uint32_t below, Ref<RowLook> (&held)[2]) {
    RowPair result;
    if (below > 0) {
        held[0] = lookOf(table, below - 1);
        result.above = table.rows[below - 1].get();
        result.aboveLook = held[0].get();
    }
    if (below < table.rows.size()) {
        held[1] = lookOf(table, below);
        result.below = table.rows[below].get();
        result.belowLook = held[1].get();
    }
    return result;
}

bool TableFlow::isMergedUp(const Table& table, std::uint32_t row) {
    if (row == 0 || row >= table.rows.size() ||
        std::ranges::none_of(table.rows[row]->cells, [](const Ref<Cell>& cell) { return continues(*cell); }))
        return false;
    Ref<RowLook> held[2];
    const RowPair rows = pairOf(table, row, held);
    for (std::size_t cell = 0; cell < rows.below->cells.size(); ++cell)
        if (de::isMergedUp(rows, cell))
            return true;
    return false;
}

// ---- What they ask for ----

Ref<RowEntry> TableFlow::textOf(const Table& table, std::uint32_t row, std::size_t leaf) {
    Ref<RowEntry> known = entryOf(table, row);
    const Document& document = state_.document;
    std::vector<ListLabel> labels;
    std::vector<std::pair<std::optional<FieldValue>, std::optional<Emu>>> values;
    bool hasNotes = false;
    for (std::size_t i = leaf, end = leaf + leavesIn(*table.rows[row]); i < end; ++i) {
        const Leaf& each = state_.leaves->all[i];
        if (!each.paragraph)
            continue;
        hasNotes = hasNotes || each.hasNotes;
        if (const ListLabel* label = state_.derived.label(each.id()))
            labels.push_back(*label);
        const std::u16string& text = (*each.paragraph)->text;
        for (std::uint32_t at = 0; each.hasFields && at < text.size(); ++at)
            if (text[at] == u'\uFFFC') {
                const FieldValue* value = state_.derived.value(each.id(), at);
                values.emplace_back(value ? std::optional(*value) : std::nullopt,
                                    state_.derived.extraWidth(each.id(), at));
            }
    }
    if (known->numbering && known->numbering == document.numbering &&
        known->defaultTabStop == document.settings->defaultTabStop && known->labels == labels &&
        known->values == values)
        return known;
    RowEntry entry = *known;
    entry.needs = nullptr;
    entry.layout = nullptr;
    entry.numbering = document.numbering;
    entry.defaultTabStop = document.settings->defaultTabStop;
    entry.labels = std::move(labels);
    entry.values = std::move(values);
    entry.hasNotes = hasNotes;
    auto result = std::make_shared<const RowEntry>(std::move(entry));
    cache_.rows().put(result);
    return result;
}

ContentWidths TableFlow::needsOf(const BlockList& blocks, std::size_t& leaf) {
    ContentWidths result;
    const auto count = [&result](const ContentWidths& each) {
        result.least = std::max(result.least, each.least);
        result.most = std::max(result.most, each.most);
    };
    for (const Block& block : blocks) {
        if (const auto* table = std::get_if<Ref<Table>>(&block)) {
            const TableProps props = cache_.resolver().table(state_.document, (*table)->props);
            const std::vector<Ref<RowNeeds>> held = needsOf(**table, leaf);
            std::vector<const RowNeeds*> rows;
            rows.reserve(held.size());
            for (const Ref<RowNeeds>& each : held)
                rows.push_back(each.get());
            count(tableNeeds(props, (*table)->grid, rows));
            for (const Ref<Row>& row : (*table)->rows)
                leaf += leavesIn(*row);
        } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
            count(needsOf((*wrapper)->children, leaf));
        } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
            count(needsOf((*field)->children, leaf));
        } else {
            const Leaf& each = state_.leaves->all[leaf++];
            count(each.paragraph ? cache_.widths(state_.document, state_.derived, each)
                                 : ContentWidths{boxWidth, boxWidth});
        }
    }
    return result;
}

Ref<RowNeeds> TableFlow::needsOf(const Table& table, std::uint32_t row, std::size_t leaf) {
    const Ref<RowEntry> known = textOf(table, row, leaf);
    if (known->needs)
        return known->needs;
    RowNeeds needs;
    const Row& node = *table.rows[row];
    const Ref<RowLook>& look = known->look;
    needs.reserve(node.cells.size());
    for (std::size_t i = 0; i < node.cells.size(); ++i) {
        const CellProps& cell = look->cells[i];
        ContentWidths content = needsOf(node.cells[i]->children, leaf);
        if (row > 0 && continues(*node.cells[i]))
            content = {}; // the text is not shown
        if (cell.noWrap.value_or(false))
            content.least = content.most;
        const Emu margins = limited(cell.marginStart.value_or(0)) + limited(cell.marginEnd.value_or(0));
        needs.push_back({look->places[i], cell.width, {content.least + margins, content.most + margins}});
    }
    RowEntry entry = *known;
    entry.needs = std::make_shared<const RowNeeds>(std::move(needs));
    auto result = std::make_shared<const RowEntry>(std::move(entry));
    cache_.rows().put(result);
    return result->needs;
}

// None for a table whose columns are those of its grid.
std::vector<Ref<RowNeeds>> TableFlow::needsOf(const Table& table, std::size_t leaf) {
    std::size_t cells = 0;
    for (const Ref<Row>& row : table.rows)
        cells += row->cells.size();
    if (cells > mostFittedCells || isFixed(cache_.resolver().table(state_.document, table.props)))
        return {};
    std::vector<Ref<RowNeeds>> result;
    result.reserve(table.rows.size());
    for (std::uint32_t row = 0; row < table.rows.size(); ++row) {
        result.push_back(needsOf(table, row, leaf));
        leaf += leavesIn(*table.rows[row]);
    }
    return result;
}

Ref<std::vector<Emu>> TableFlow::columnsOf(const Table& table, std::size_t leaf, Emu width) {
    const std::vector<Ref<RowNeeds>> held = needsOf(table, leaf);
    std::vector<const RowNeeds*> rows;
    rows.reserve(held.size());
    for (const Ref<RowNeeds>& each : held)
        rows.push_back(each.get());
    return std::make_shared<const std::vector<Emu>>(
        tableColumns(cache_.resolver().table(state_.document, table.props), table.grid, rows, width));
}

Ref<std::vector<Emu>> TableFlow::columnsOf(std::size_t table) {
    const Leaves& leaves = *state_.leaves;
    const std::size_t leaf = leaves.tables[table].first;
    const std::size_t section = leaf < leaves.all.size() ? leaves.all[leaf].section : 0;
    return columnsOf(**leaves.tables[table].table, leaf,
                     emptyPage(*leaves.sections[section]).body.rect.width);
}

std::uint32_t TableFlow::headersOf(const Table& table, std::uint32_t last) {
    std::uint32_t result = 0;
    while (result <= last && result < table.rows.size() &&
           lookOf(table, result)->props.repeatAsHeader.value_or(false))
        ++result;
    return result;
}

TableAt TableFlow::at(const Table& table, Ref<std::vector<Emu>> columns) {
    return {&table, cache_.resolver().table(state_.document, table.props), std::move(columns)};
}

} // namespace de
