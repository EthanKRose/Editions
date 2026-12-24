#include "core/commands/cell_borders.h"

#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/style/resolver.h"
#include "core/style/shown_border.h"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace de {

namespace {

struct Index {
    std::size_t row = 0, cell = 0;
    bool operator==(const Index&) const = default;
};

// A piece of a line between the cells of a table, as long as the same two cells meet there, or one and none.
struct Stretch {
    std::optional<Index> cells[2];                        // above and below it, or before and behind it
    BorderSide sides[2];                                  // their borders there
    std::optional<Border> AreaBorders::* which = nullptr; // null: none of its cells is touched
    Border shown;                                         // of these two
    Border wanted; // what a command wants to show here: `shown`, until that is changed
    bool isChanged = false;
};
using Stretches = std::vector<Stretch>;

// The lines at the touched cells, by the same rule as layout has (shown_border.h).
class Lines {
public:
    Lines(const Document& document, const TableArea& area) : area_(area), rows_(area.table->rows) {
        StyleResolver resolver;
        look_ = resolver.table(document, area.table->props);
        const std::size_t first = area.firstRow > 0 ? area.firstRow - 1 : 0;
        shapes_.resize(rows_.size());
        for (std::size_t i = first; i < std::min(area.endRow + 1, rows_.size()); ++i) {
            const std::vector<Ref<Cell>>& cells = rows_[i]->cells;
            shapes_[i].places = placesOf(*rows_[i]);
            for (std::size_t j = 0; j < cells.size(); ++j)
                shapes_[i].looks.push_back(
                    resolver.cell(document, cells[j]->props,
                                  {area.table->props, static_cast<std::uint32_t>(i),
                                   static_cast<std::uint32_t>(rows_.size()), static_cast<std::uint32_t>(j),
                                   static_cast<std::uint32_t>(cells.size())}));
        }
    }

    // Calls visit(stretches, isAcross) for each line between two rows, from side to side, and for each edge
    // in a row, which is one stretch. Without those inside a merged cell.
    template <class Visit> void each(const Visit& visit) const {
        for (std::size_t i = area_.firstRow; i <= area_.endRow; ++i) {
            visit(across(i), true);
            for (std::size_t edge = 0; i < area_.endRow && edge <= shapes_[i].places.size(); ++edge)
                visit(down(i, edge), false);
        }
    }

private:
    struct Shape {
        std::vector<Place> places;
        std::vector<CellProps> looks;
    };

    bool isTouched(const std::optional<Index>& at) const {
        if (!at || at->row < area_.firstRow || at->row >= area_.endRow)
            return false;
        const Place& place = shapes_[at->row].places[at->cell];
        return place.column < area_.endColumn && place.end() > area_.firstColumn;
    }

    // The line above the row, or at the end of the table.
    Stretches across(std::size_t row) const {
        std::vector<std::uint64_t> edges;
        for (std::size_t i = row > 0 ? row - 1 : 0; i < std::min(row + 1, rows_.size()); ++i)
            for (const Place& place : shapes_[i].places) {
                edges.push_back(place.column);
                edges.push_back(place.end());
            }
        std::ranges::sort(edges);
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        std::size_t next[2] = {0, 0};
        const auto cellAt = [&](std::size_t side, std::uint64_t column) -> std::optional<Index> {
            if (row + side == 0 || row + side > rows_.size())
                return {};
            const std::vector<Place>& places = shapes_[row + side - 1].places;
            while (next[side] < places.size() && places[next[side]].end() <= column)
                ++next[side];
            if (next[side] == places.size() || places[next[side]].column > column)
                return {};
            return Index{row + side - 1, next[side]};
        };
        Stretches result;
        for (const std::uint64_t column : edges) {
            const std::optional<Index> above = cellAt(0, column), below = cellAt(1, column);
            // A cell that goes on is as wide as the one above it.
            if ((!above && !below) || (above && below && continues(*rows_[row]->cells[below->cell])))
                continue;
            Stretch each{{above, below}, {}, nullptr, {}, {}, false};
            if (above)
                each.sides[0] = sideAcross(look_, shapes_[row - 1].looks[above->cell], false, !below);
            if (below)
                each.sides[1] = sideAcross(look_, shapes_[row].looks[below->cell], true, !above);
            each.shown = each.wanted = shownBorder(each.sides[0], each.sides[1]);
            if (isTouched(above) || isTouched(below))
                each.which = row == area_.firstRow ? &AreaBorders::top
                             : row == area_.endRow ? &AreaBorders::bottom
                                                   : &AreaBorders::insideH;
            result.push_back(each);
        }
        return result;
    }

    Stretches down(std::size_t row, std::size_t edge) const {
        const std::size_t count = shapes_[row].places.size();
        if (count == 0)
            return {};
        Stretch result;
        for (const std::size_t side : {0U, 1U}) {
            if (edge + side == 0 || edge + side > count)
                continue;
            const std::size_t cell = edge + side - 1;
            result.cells[side] = Index{row, cell};
            result.sides[side] = sideDown(look_, *rows_[row]->cells[cell]->props, shapes_[row].looks[cell],
                                          side == 1, edge == 0 || edge == count);
        }
        const bool isBefore = isTouched(result.cells[0]), isBehind = isTouched(result.cells[1]);
        if (isBefore || isBehind)
            result.which = !isBehind   ? &AreaBorders::end
                           : !isBefore ? &AreaBorders::start
                                       : &AreaBorders::insideV;
        result.shown = result.wanted = shownBorder(result.sides[0], result.sides[1]);
        return {result};
    }

    const TableArea& area_;
    const std::vector<Ref<Row>>& rows_;
    TableProps look_;
    std::vector<Shape> shapes_; // of the touched rows and those beside them
};

// New borders, kept until all are known, since the change of a cell is recorded once.
class NewBorders {
public:
    explicit NewBorders(const Table& table) : table_(table), now_(table.rows.size()) {}

    void set(Index at, std::optional<Border> CellProps::* side, const Border& border) {
        std::vector<std::optional<CellProps>>& row = now_[at.row];
        row.resize(table_.rows[at.row]->cells.size());
        std::optional<CellProps>& props = row[at.cell];
        if (!props)
            props = *table_.rows[at.row]->cells[at.cell]->props;
        (*props).*side = border;
    }

    Transaction transaction(const EditContext& context) const {
        Revisions revisions(context);
        std::vector<Ref<Row>> rows = table_.rows;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            Row row = *rows[i];
            for (std::size_t j = 0; j < now_[i].size(); ++j)
                if (const std::optional<CellProps>& props = now_[i][j];
                    props && *props != *row.cells[j]->props)
                    row.cells[j] = std::make_shared<const Cell>(
                        revisions.formatted(*row.cells[j], std::make_shared<const CellProps>(*props)));
            if (row.cells != rows[i]->cells)
                rows[i] = std::make_shared<const Row>(std::move(row));
        }
        const std::optional<ReplaceChildren> step =
            stepForChanged(table_.id, 0, table_.rows, rows, std::equal_to<>());
        return step ? Transaction{{*step}, context.selection, UndoLabel::TableFormat} : Transaction{};
    }

private:
    const Table& table_;
    std::vector<std::vector<std::optional<CellProps>>> now_;
};

// Finds borders for the cells along a line, so that it shows what is wanted. Each cell has one border for all
// of its side, so where cells over several columns lie across from others, the choice for one depends on the
// next. Goes along the line once and keeps the best way to each pair of choices for the two cells there.
class Solver {
public:
    explicit Solver(const Stretches& line) : line_(line) {
        for (const std::size_t side : {0U, 1U})
            for (std::size_t i = 0, end = 0; i < line.size(); i = end) {
                end = i + 1;
                while (line[i].cells[side] && end < line.size() &&
                       line[end].cells[side] == line[i].cells[side])
                    ++end;
                parts_[side].push_back(partOf(i, end, side));
            }
    }

    // Calls set(cell, side, border) for each that gets one. `side`: 0 if the cell comes before the line.
    template <class Set> void run(const Set& set) {
        std::vector<std::vector<Way>> ways(line_.size()); // for each pair of choices
        std::size_t at[2] = {0, 0};
        for (std::size_t i = 0; i < line_.size(); ++i) {
            const bool isNew[2] = {parts_[0][at[0]].from == i, parts_[1][at[1]].from == i};
            const Part &before = parts_[0][at[0]], &behind = parts_[1][at[1]];
            // The best way up to here, for each choice of a cell that goes on.
            std::vector<Way> known((isNew[0] ? 1 : before.choices.size()) *
                                   (isNew[1] ? 1 : behind.choices.size()));
            const auto knownAt = [&](std::size_t first, std::size_t second) -> Way& {
                return known[(isNew[0] ? 0 : first) * (isNew[1] ? 1 : behind.choices.size()) +
                             (isNew[1] ? 0 : second)];
            };
            if (i > 0) {
                const std::size_t seconds = parts_[1][at[1] - (isNew[1] ? 1 : 0)].choices.size();
                for (std::size_t from = 0; from < ways[i - 1].size(); ++from)
                    if (Way& best = knownAt(from / seconds, from % seconds);
                        !best.isThere || ways[i - 1][from].cost < best.cost)
                        best = {ways[i - 1][from].cost, from, true};
            }
            for (std::size_t first = 0; first < before.choices.size(); ++first)
                for (std::size_t second = 0; second < behind.choices.size(); ++second) {
                    Way way = knownAt(first, second);
                    way.isThere = true;
                    way.cost.unlike += (isNew[0] ? before.choices[first].cost : 0) +
                                       (isNew[1] ? behind.choices[second].cost : 0);
                    const Border shown = shownBorder(sideOf(i, 0, before.choices[first]),
                                                     sideOf(i, 1, behind.choices[second]));
                    if (shown != line_[i].wanted) {
                        const std::size_t spoilt = isSpoilt(line_[i], shown) ? 1 : 0;
                        (line_[i].which ? way.cost.spoilt : way.cost.spoiltBeside) += spoilt;
                        ++(line_[i].which ? way.cost.wrong : way.cost.wrongBeside);
                    }
                    ways[i].push_back(way);
                }
            for (const std::size_t side : {0U, 1U})
                at[side] += parts_[side][at[side]].end == i + 1 ? 1 : 0;
        }
        // Back along the best way.
        std::size_t choice = 0;
        for (std::size_t i = line_.size(); i-- > 0;) {
            if (i + 1 == line_.size())
                choice = static_cast<std::size_t>(std::ranges::min_element(ways[i], {}, &Way::cost) -
                                                  ways[i].begin());
            for (const std::size_t side : {0U, 1U})
                at[side] -= at[side] == parts_[side].size() || parts_[side][at[side]].from > i ? 1 : 0;
            const std::size_t seconds = parts_[1][at[1]].choices.size();
            for (const std::size_t side : {0U, 1U}) {
                const Part& part = parts_[side][at[side]];
                const Choice& chosen = part.choices[side == 0 ? choice / seconds : choice % seconds];
                if (part.cell && part.from == i && chosen.border)
                    set(*part.cell, side, *chosen.border);
            }
            choice = ways[i][choice].from;
        }
    }

private:
    // In how many stretches or cells something is not as it should be. What counts first comes first.
    struct Cost {
        std::size_t spoilt = 0; // of the touched cells, with a style or color that nobody has asked for
        std::size_t wrong = 0;  // all of the touched cells that do not show what is wanted
        std::size_t spoiltBeside = 0, wrongBeside = 0; // the same of the others
        std::size_t unlike = 0; // cells with another border than they should have, though it shows nowhere
        auto operator<=>(const Cost&) const = default;
    };
    struct Way {
        Cost cost;
        std::size_t from = 0; // the pair of choices at the stretch before
        bool isThere = false;
    };
    struct Choice {
        std::optional<Border> border; // nothing: as it is
        std::size_t cost = 0;
    };
    // One cell along the line, or a stretch without one.
    struct Part {
        std::optional<Index> cell;
        std::size_t from = 0, end = 0; // of the stretches
        std::vector<Choice> choices;
    };

    // Worse than a border that stays, or only does not get its new width.
    static bool isSpoilt(const Stretch& at, const Border& now) {
        return (now.style != at.shown.style && now.style != at.wanted.style) ||
               (now.color != at.shown.color && now.color != at.wanted.color);
    }

    Part partOf(std::size_t from, std::size_t end, std::size_t side) const {
        Part result{line_[from].cells[side], from, end, {Choice()}};
        if (!result.cell)
            return result;
        bool isTouching = false, isBeyond = false, isUniform = true, isChanged = false, isVisible = false;
        for (std::size_t i = from; i < end; ++i) {
            const Stretch& each = line_[i];
            isTouching = isTouching || each.which;
            isBeyond = isBeyond || !each.which;
            isUniform = isUniform && each.wanted == line_[from].wanted;
            isChanged = isChanged || each.isChanged;
            isVisible = isVisible ||
                        (each.sides[side].isOfCell && each.sides[side].border.style != BorderStyle::None);
        }
        if (!isTouching) // neither touched nor across from a touched cell
            return result;
        // Both cells at a line get what shows there. One with different borders along its side has to get
        // another if it has one. One that goes on beside the touched cells is better left alone.
        const bool isGiven = isChanged && !isBeyond && (isUniform || isVisible);
        result.choices.front().cost = isGiven ? 1 : 0;
        const auto add = [&](const Border& border, std::size_t cost) {
            if (std::ranges::find(result.choices, border, &Choice::border) == result.choices.end())
                result.choices.push_back({border, cost});
        };
        for (std::size_t i = from; i < end; ++i)
            add(line_[i].wanted,
                isGiven && (isUniform || line_[i].wanted.style != BorderStyle::None) ? 0 : 1);
        add(Border(), 2);
        return result;
    }
    BorderSide sideOf(std::size_t stretch, std::size_t side, const Choice& choice) const {
        return choice.border ? BorderSide{*choice.border, true} : line_[stretch].sides[side];
    }

    const Stretches& line_;
    std::vector<Part> parts_[2];
};

// Shows at each stretch of the touched cells what `wanted(stretch)` gives; nothing: what is there stays.
template <class Wanted> Transaction showing(const EditContext& context, const Wanted& wanted) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    NewBorders result(*area->table);
    Lines(context.document, *area).each([&](Stretches line, bool isAcross) {
        bool isAny = false;
        for (Stretch& each : line)
            if (const std::optional<Border> border = each.which ? wanted(each) : std::nullopt) {
                each.wanted = border->style == BorderStyle::None ? Border() : *border;
                each.isChanged = isAny = true;
            }
        if (!isAny)
            return;
        Solver(line).run([&](Index at, std::size_t side, const Border& border) {
            result.set(at,
                       isAcross ? (side == 0 ? &CellProps::borderBottom : &CellProps::borderTop)
                                : (side == 0 ? &CellProps::borderEnd : &CellProps::borderStart),
                       border);
        });
    });
    return result.transaction(context);
}

} // namespace

AreaBorders bordersOf(const EditContext& context) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    AreaBorders result, first;
    Lines(context.document, *area).each([&](const Stretches& line, bool /*isAcross*/) {
        for (const Stretch& each : line) {
            if (!each.which)
                continue;
            std::optional<Border>&known = first.*each.which, &common = result.*each.which;
            if (!known)
                known = common = each.wanted;
            else if (*known != each.wanted)
                common.reset();
        }
    });
    return result;
}

Transaction applyBorders(const EditContext& context, const AreaBorders& borders) {
    return showing(context, [&](const Stretch& each) { return borders.*each.which; });
}

Transaction changeBorders(const EditContext& context,
                          const std::function<std::optional<Border>(std::optional<Border> AreaBorders::* line,
                                                                    const Border& now)>& change) {
    return showing(context, [&](const Stretch& each) {
        return each.wanted.style == BorderStyle::None ? std::nullopt : change(each.which, each.wanted);
    });
}

} // namespace de
