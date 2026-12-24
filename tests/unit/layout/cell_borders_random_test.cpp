#include "core/commands/cell_borders.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/style/resolver.h"
#include "layout/table_borders.h"
#include "support/table_notation.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

// What the commands for the borders of cells say and do, against the lines that layout shows, in random
// tables: cells over several columns and rows, columns that rows leave empty, from right to left, styles.

using namespace de;
using namespace de::test;

namespace {

using WhichLine = std::optional<Border> AreaBorders::*;
constexpr std::array<WhichLine, 6> allLines{&AreaBorders::top, &AreaBorders::bottom,  &AreaBorders::start,
                                            &AreaBorders::end, &AreaBorders::insideH, &AreaBorders::insideV};

class Random {
public:
    explicit Random(std::uint64_t seed) : next_(seed) {}
    std::size_t below(std::size_t count) { return static_cast<std::size_t>(next_() % count); }
    bool oneIn(std::size_t count) { return below(count) == 0; }
    std::optional<Border> border() { return oneIn(4) ? Border() : visible(); }
    Border visible() {
        const BorderStyle styles[] = {BorderStyle::Single, BorderStyle::Single, BorderStyle::Dotted,
                                      BorderStyle::Double};
        const Color colors[] = {{}, {false, 0x0000FF}, {false, 0x00FF00}};
        return {styles[below(4)], below(2) == 0 ? 4U : 12U, 0, colors[below(3)]};
    }

private:
    std::mt19937_64 next_;
};

// Rows of cells over one or two columns. Some go on from the one above, and some rows have empty columns.
std::u16string notationOf(Random& random) {
    const std::size_t rows = 2 + random.below(3), columns = 2 + random.below(4);
    const bool isRagged = random.oneIn(3);
    struct Drawn {
        Place place;
        char16_t sign = 0; // _ or ^
    };
    std::vector<std::vector<Drawn>> drawn(rows);
    std::size_t count = 0;
    for (std::size_t row = 0; row < rows; ++row) {
        std::uint64_t at = isRagged && random.oneIn(3) ? 1 : 0;
        const std::uint64_t end = columns - (isRagged && random.oneIn(3) && at == 0 ? 1 : 0);
        while (at < end) {
            Drawn cell{{at, at + 1 < end && random.oneIn(3) ? 2U : 1U}};
            if (row > 0 && random.oneIn(4))
                for (Drawn& above : drawn[row - 1])
                    if (above.place == cell.place) {
                        above.sign = above.sign == 0 ? u'_' : above.sign;
                        cell.sign = u'^';
                    }
            at = cell.place.end();
            drawn[row].push_back(cell);
            ++count;
        }
    }
    const std::size_t one = random.below(count), other = random.below(count);
    std::u16string result;
    std::size_t index = 0;
    for (std::size_t row = 0; row < rows; ++row) {
        result += row > 0 ? u" / " : u"";
        result.append(static_cast<std::size_t>(drawn[row].front().place.column), u'.');
        for (const Drawn& cell : drawn[row]) {
            result += index == std::min(one, other) ? u"[" : u"";
            result += index == std::max(one, other) ? u"]" : u"";
            result += cell.sign != 0 ? std::u16string(1, cell.sign) : std::u16string();
            result += static_cast<char16_t>(u'a' + index++);
            result += cell.place.span == 2 ? u"- " : u" ";
        }
        result.append(columns - static_cast<std::size_t>(drawn[row].back().place.end()), u'.');
    }
    return result;
}

template <class Props> void setSome(Random& random, Props& props, std::size_t rare, bool withInside) {
    for (const auto side : {&Props::borderTop, &Props::borderBottom, &Props::borderStart, &Props::borderEnd})
        if (random.oneIn(rare))
            props.*side = random.border();
    if (!withInside)
        return;
    for (const auto side : {&Props::borderInsideH, &Props::borderInsideV})
        if (random.oneIn(rare))
            props.*side = random.border();
}

tables::Case randomTable(Random& random) {
    tables::Case result = tables::withTable(tables::parse(notationOf(random)), [&](Table& table) {
        TableProps props;
        setSome(random, props, 1 + random.below(4), true);
        props.rightToLeft = random.oneIn(4);
        if (random.oneIn(3)) {
            props.style = "T";
            props.look = TableLook{.firstRow = true, .firstColumn = random.oneIn(2)};
        }
        table.props = ref(props);
        const std::size_t rare = 1 + random.below(6);
        for (std::size_t row = 0; row < table.rows.size(); ++row)
            tables::changeRow(table, row, [&](Row& changed) {
                for (Ref<Cell>& each : changed.cells) {
                    Cell cell = *each;
                    CellProps look = *cell.props;
                    setSome(random, look, rare, false);
                    cell.props = ref(look);
                    each = ref(std::move(cell));
                }
            });
    });
    Style style;
    style.id = "T";
    style.kind = StyleKind::Table;
    TableProps ofTable;
    setSome(random, ofTable, 2, true);
    style.table = ref(ofTable);
    for (const TablePart part : {TablePart::WholeTable, TablePart::FirstRow, TablePart::FirstColumn}) {
        CellProps look;
        setSome(random, look, 3, true);
        style.parts.emplace_back().part = part;
        style.parts.back().cell = ref(look);
    }
    StyleSheet sheet = *result.document.styles;
    sheet.styles.push_back(ref(std::move(style)));
    result.document.styles = ref(std::move(sheet));
    return result;
}

// A piece of a line that is one column or one row long: `at` is the column, or the edge between two.
struct Spot {
    bool isAcross = false;
    std::size_t row = 0, at = 0;
    std::optional<std::size_t> before, behind; // the cells there: above and below, or beside
    Border shown;
    WhichLine which = nullptr; // of the touched cells, if it is at one of them
};
bool isMerged(const Table& table, std::size_t row, std::size_t cell) {
    return row > 0 && table.rows[row]->cells[cell]->props->verticalMerge == VerticalMerge::Continue;
}

// All of them, as layout shows them. None of those inside a merged cell.
std::vector<Spot> spotsOf(const Document& document, const TableArea& area) {
    const Table& table = tables::tableOf(document);
    StyleResolver resolver;
    const TableProps props = resolver.table(document, table.props);
    const auto count = static_cast<std::uint32_t>(table.rows.size());
    std::vector<RowLook> looks(count);
    for (std::uint32_t row = 0; row < count; ++row) {
        const std::vector<Ref<Cell>>& cells = table.rows[row]->cells;
        looks[row].places = placesOf(*table.rows[row]);
        for (std::uint32_t cell = 0; cell < cells.size(); ++cell)
            looks[row].cells.push_back(
                resolver.cell(document, cells[cell]->props,
                              {table.props, row, count, cell, static_cast<std::uint32_t>(cells.size())}));
    }
    constexpr Emu wide = 100'000'000;
    std::vector<Emu> columns;
    for (std::size_t i = 0; i <= table.grid.size(); ++i)
        columns.push_back(static_cast<Emu>(i) * wide);
    const auto cellAt = [&](std::size_t row, std::size_t column) {
        std::optional<std::size_t> result;
        for (std::size_t i = 0; row < count && i < looks[row].places.size(); ++i)
            if (looks[row].places[i].column <= column && column < looks[row].places[i].end())
                result = i;
        return result;
    };
    const auto isTouched = [&](std::size_t row, std::optional<std::size_t> cell) {
        return cell && row >= area.firstRow && row < area.endRow &&
               looks[row].places[*cell].column < area.endColumn &&
               looks[row].places[*cell].end() > area.firstColumn;
    };
    const auto shownAt = [](const std::vector<TableLine>& lines, Emu x) {
        const auto found = std::ranges::find_if(lines, [x](const TableLine& line) {
            return line.rect.x <= x && x < line.rect.x + line.rect.width;
        });
        return found == lines.end() ? Border() : found->border;
    };
    std::vector<Spot> result;
    for (std::size_t row = 0; row <= count; ++row) {
        RowPair rows;
        if (row > 0) {
            rows.above = table.rows[row - 1].get();
            rows.aboveLook = &looks[row - 1];
        }
        if (row < count) {
            rows.below = table.rows[row].get();
            rows.belowLook = &looks[row];
        }
        const std::vector<TableLine> across = linesAcross(props, rows, columns);
        for (std::size_t column = 0; column < table.grid.size(); ++column) {
            const auto above = row > 0 ? cellAt(row - 1, column) : std::nullopt, below = cellAt(row, column);
            if ((!above && !below) || (below && isMerged(table, row, *below)))
                continue;
            const bool isAny = (row > 0 && isTouched(row - 1, above)) || isTouched(row, below);
            result.push_back({true, row, column, above, below,
                              shownAt(across, static_cast<Emu>(column) * wide + wide / 2),
                              !isAny                 ? nullptr
                              : row == area.firstRow ? &AreaBorders::top
                              : row == area.endRow   ? &AreaBorders::bottom
                                                     : &AreaBorders::insideH});
        }
        if (row == count)
            break;
        const std::vector<TableLine> down = linesDown(props, *table.rows[row], looks[row], columns, 1);
        for (std::size_t edge = 0; edge <= looks[row].places.size(); ++edge) {
            const auto before = edge > 0 ? std::optional(edge - 1) : std::nullopt;
            const auto behind = edge < looks[row].places.size() ? std::optional(edge) : std::nullopt;
            const std::uint64_t column =
                behind ? looks[row].places[edge].column : looks[row].places.back().end();
            const bool isBefore = isTouched(row, before), isBehind = isTouched(row, behind);
            result.push_back({false, row, edge, before, behind,
                              shownAt(down, static_cast<Emu>(column) * wide),
                              isBefore && isBehind ? &AreaBorders::insideV
                              : isBefore           ? &AreaBorders::end
                              : isBehind           ? &AreaBorders::start
                                                   : nullptr});
        }
    }
    return result;
}

// What the cell on one side of the spot has itself. There is one.
std::optional<Border> CellProps::* sideAt(const Spot& spot, bool isBefore) {
    if (spot.isAcross)
        return isBefore ? &CellProps::borderBottom : &CellProps::borderTop;
    return isBefore ? &CellProps::borderEnd : &CellProps::borderStart;
}
std::size_t rowAt(const Spot& spot, bool isBefore) { return spot.row - (spot.isAcross && isBefore ? 1 : 0); }
std::optional<Border> borderAt(const Document& document, const Spot& spot, bool isBefore) {
    const Row& row = *tables::tableOf(document).rows.at(rowAt(spot, isBefore));
    return row.cells.at((isBefore ? spot.before : spot.behind).value_or(0))->props.get()->*sideAt(spot,
                                                                                                  isBefore);
}
Document withBorder(const Document& document, const Spot& spot, bool isBefore,
                    const std::optional<Border>& border) {
    const auto change = [&](Row& row) {
        Ref<Cell>& cell = row.cells.at((isBefore ? spot.before : spot.behind).value_or(0));
        Cell copy = *cell;
        CellProps props = *copy.props;
        props.*sideAt(spot, isBefore) = border;
        copy.props = ref(props);
        cell = ref(std::move(copy));
    };
    return tables::withTable({document, {}},
                             [&](Table& table) { tables::changeRow(table, rowAt(spot, isBefore), change); })
        .document;
}

// A side of a cell: before the line or not, and the first and the last of its spots there.
struct SideOfCell {
    bool isBefore = false;
    std::size_t first = 0, last = 0;
};
std::vector<SideOfCell> sidesOf(const std::vector<Spot>& line) {
    std::vector<SideOfCell> result;
    for (const bool isBefore : {true, false})
        for (std::size_t i = 0; i < line.size(); ++i) {
            const auto& cell = isBefore ? line[i].before : line[i].behind;
            if (!cell)
                continue;
            if (i > 0 && cell == (isBefore ? line[i - 1].before : line[i - 1].behind))
                result.back().last = i;
            else
                result.push_back({isBefore, i, i});
        }
    return result;
}

// Whether borders of cells can show something good at each spot of a line between two rows, or at one edge in
// a row: tries for each side of a cell what it has now, none, and each of the borders, one for each spot.
// Only for the touched cells and those across from them, as a command has nothing to do with others.
// `isNear`: only the borders of the spots along that cell, not one that is wanted elsewhere.
class Search {
public:
    using IsGood = std::function<bool(std::size_t, const Border&)>;
    Search(const std::vector<Spot>& line, const std::vector<Border>& borders, bool isNear)
        : line_(line), sides_(sidesOf(line)) {
        std::erase_if(sides_, [&line](const SideOfCell& side) {
            return std::none_of(line.begin() + static_cast<std::ptrdiff_t>(side.first),
                                line.begin() + static_cast<std::ptrdiff_t>(side.last) + 1,
                                [](const Spot& spot) { return spot.which != nullptr; });
        });
        for (const SideOfCell& side : sides_) {
            std::vector<Border>& choices = choices_.emplace_back(1);
            for (std::size_t i = 0; i < borders.size(); ++i)
                if ((!isNear || (side.first <= i && i <= side.last)) &&
                    std::ranges::find(choices, borders[i]) == choices.end())
                    choices.push_back(borders[i]);
        }
    }

    bool isPossible(const Document& document, const IsGood& isGood, std::size_t next = 0) const {
        const std::vector<Spot> now = spotsOf(document, {});
        for (std::size_t i = 0; i < line_.size(); ++i) {
            const Spot& spot = line_[i];
            if (std::any_of(sides_.begin() + static_cast<std::ptrdiff_t>(next), sides_.end(),
                            [i](const SideOfCell& side) { return side.first <= i && i <= side.last; }))
                continue; // not known yet
            const auto found = std::ranges::find_if(now, [&spot](const Spot& each) {
                return each.isAcross == spot.isAcross && each.row == spot.row && each.at == spot.at;
            });
            if (!isGood(i, found->shown))
                return false;
        }
        if (next == sides_.size() || isPossible(document, isGood, next + 1))
            return true;
        const SideOfCell& side = sides_[next];
        return std::ranges::any_of(choices_[next], [&](const Border& border) {
            return isPossible(withBorder(document, line_[side.first], side.isBefore, border), isGood,
                              next + 1);
        });
    }

private:
    const std::vector<Spot>& line_;
    std::vector<SideOfCell> sides_;
    std::vector<std::vector<Border>> choices_; // for each side
};

struct Counts {
    std::size_t exact = 0, spilt = 0, impossible = 0;
};

// Another style or color than before that nobody has asked for.
bool isSpoilt(const Border& before, const Border& wanted, const Border& now) {
    return (now.style != before.style && now.style != wanted.style) ||
           (now.color != before.color && now.color != wanted.color);
}

// Every spot of the touched cells shows what is asked for, if anything is, and the others what they did. Only
// where no borders of cells can show that, others may change too, and only where even that is impossible,
// those of the touched cells. Even then, none gets a wrong style or color if what is wanted along the cells
// gives a way without.
void check(const Document& before, const Document& after, const TableArea& area,
           const std::function<std::optional<Border>(const Spot&)>& asked, Counts& counts) {
    const std::vector<Spot> old = spotsOf(before, area), now = spotsOf(after, area);
    REQUIRE(old.size() == now.size());
    for (std::size_t from = 0, end = 0; from < old.size(); from = end) {
        end = from + 1; // of the line, or of the one edge
        while (old[from].isAcross && end < old.size() && old[end].isAcross && old[end].row == old[from].row)
            ++end;
        const auto part = [from, end](const std::vector<Spot>& all) {
            return std::vector<Spot>(all.begin() + static_cast<std::ptrdiff_t>(from),
                                     all.begin() + static_cast<std::ptrdiff_t>(end));
        };
        const std::vector<Spot> line = part(old), shown = part(now);
        std::vector<std::optional<Border>> askedFor;
        std::vector<Border> wanted;
        for (const Spot& spot : line) {
            askedFor.push_back(spot.which ? asked(spot) : std::nullopt);
            wanted.push_back(askedFor.back().value_or(spot.shown));
        }
        INFO("line " << (line.front().isAcross ? "across " : "down ") << line.front().row << ", "
                     << line.front().at);

        const Search search(line, wanted, false), near(line, wanted, true);
        const auto isRight = [&](std::size_t i, const Border& border) { return border == wanted[i]; };
        const auto isRightInside = [&](std::size_t i, const Border& border) {
            return !line[i].which || border == wanted[i];
        };
        const auto isUnspoiltInside = [&](std::size_t i, const Border& border) {
            return !line[i].which || !isSpoilt(line[i].shown, wanted[i], border);
        };
        const auto isUnspoiltBeside = [&](std::size_t i, const Border& border) {
            return line[i].which ? border == wanted[i] : !isSpoilt(line[i].shown, wanted[i], border);
        };
        const auto holds = [&](const Search::IsGood& isGood) {
            for (std::size_t i = 0; i < line.size(); ++i)
                if (!isGood(i, shown[i].shown))
                    return false;
            return true;
        };
        const bool isAllRight = holds(isRightInside);
        if (holds(isRight)) {
            ++counts.exact;
        } else if (isAllRight) {
            ++counts.spilt;
            CHECK_FALSE(search.isPossible(before, isRight));
            if (!holds(isUnspoiltBeside))
                CHECK_FALSE(near.isPossible(before, isUnspoiltBeside));
        } else {
            ++counts.impossible;
            CHECK_FALSE(search.isPossible(before, isRightInside));
            if (!holds(isUnspoiltInside))
                CHECK_FALSE(near.isPossible(before, isUnspoiltInside));
        }

        for (const SideOfCell& side : sidesOf(line)) {
            const std::optional<Border> had = borderAt(before, line[side.first], side.isBefore),
                                        has = borderAt(after, line[side.first], side.isBefore);
            bool isBeyond = false, isUniform = true;
            for (std::size_t i = side.first; i <= side.last; ++i) {
                isBeyond = isBeyond || !line[i].which;
                isUniform = isUniform && askedFor[i] && askedFor[i] == askedFor[side.first];
            }
            // The cells on both sides say the same, where nothing else is asked for along one of them.
            if (isAllRight && isUniform)
                CHECK(has == askedFor[side.first]);
            // A neighbour that goes on beside the touched cells is written only for what shows.
            if (isBeyond && has != had) {
                const std::vector<Spot> without =
                    part(spotsOf(withBorder(after, line[side.first], side.isBefore, had), area));
                CHECK_FALSE(std::ranges::equal(without, shown, {}, &Spot::shown, &Spot::shown));
            }
        }
    }
}

// But for its borders, the table is what it was.
Table withoutBorders(Table table) {
    for (std::size_t row = 0; row < table.rows.size(); ++row)
        tables::changeRow(table, row, [](Row& changed) {
            for (Ref<Cell>& each : changed.cells) {
                Cell cell = *each;
                CellProps props = *cell.props;
                props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = std::nullopt;
                cell.props = ref(props);
                each = ref(std::move(cell));
            }
        });
    return table;
}

// Runs it on 4,000 random tables with a selection.
void forRandomTables(const std::function<void(Random&, Editor&, const TableArea&)>& test) {
    for (std::uint64_t seed = 0; seed < 4000; ++seed) {
        Random random(seed);
        const tables::Case start = randomTable(random);
        INFO("seed " << seed << ": " << tables::print(start.document, start.selection));
        REQUIRE(validate(start.document).empty());
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        const std::optional<TableArea> area = touchedArea(editor.document(), editor.selection());
        REQUIRE(area);
        if (area) // for clang-tidy
            test(random, editor, *area);
    }
}
// Runs it as one step at most, and gives the document from before.
Document run(Editor& editor, const Transaction& transaction) {
    const Document before = editor.document();
    const Selection selection = editor.selection();
    CHECK(transaction.steps.size() <= 1);
    REQUIRE(editor.run(transaction).ok());
    CHECK(editor.selection() == selection);
    CHECK(withoutBorders(tables::tableOf(editor.document())) == withoutBorders(tables::tableOf(before)));
    return before;
}

} // namespace

TEST_CASE("the borders of the touched cells are those that show") {
    forRandomTables([](Random&, Editor& editor, const TableArea& area) {
        const std::vector<Spot> spots = spotsOf(editor.document(), area);
        const AreaBorders now = bordersOf(editor.context());
        for (std::size_t i = 0; i < allLines.size(); ++i) {
            std::optional<Border> common;
            bool isMixed = false;
            for (const Spot& spot : spots)
                if (spot.which == allLines.at(i)) {
                    isMixed = isMixed || (common && *common != spot.shown);
                    common = spot.shown;
                }
            INFO("line " << i);
            CHECK(now.*allLines.at(i) == (isMixed ? std::nullopt : common));
        }
    });
}

TEST_CASE("a change of the borders that show shows, and nothing else changes") {
    Counts counts;
    forRandomTables([&counts](Random& random, Editor& editor, const TableArea& area) {
        const std::size_t what = random.below(4);
        const WhichLine kept = random.oneIn(3) ? allLines.at(random.below(6)) : nullptr;
        const bool isOnlyThin = random.oneIn(3); // the others along the same line stay
        const auto changed = [&](WhichLine line, const Border& now) {
            Border border = now;
            if (what == 0 || what == 3)
                border.eighthPoints = 48;
            if (what == 1 || what == 3)
                border.color = {false, 0xFF0000};
            if (what == 2)
                border.style = BorderStyle::Dashed;
            return line == kept || (isOnlyThin && now.eighthPoints != 4) ? std::nullopt
                                                                         : std::optional(border);
        };
        const Document before = run(editor, changeBorders(editor.context(), changed));
        check(
            before, editor.document(), area,
            [&](const Spot& spot) {
                return spot.shown.style == BorderStyle::None ? std::nullopt : changed(spot.which, spot.shown);
            },
            counts);
    });
    CAPTURE(counts.exact, counts.spilt, counts.impossible);
    CHECK(counts.exact > 50 * (counts.spilt + counts.impossible));
}

TEST_CASE("borders given to lines show there, and nothing else changes") {
    Counts counts;
    forRandomTables([&counts](Random& random, Editor& editor, const TableArea& area) {
        AreaBorders given;
        for (const WhichLine line : allLines)
            if (random.oneIn(2))
                given.*line = random.border();
        const Document before = run(editor, applyBorders(editor.context(), given));
        check(before, editor.document(), area, [&](const Spot& spot) { return given.*spot.which; }, counts);
    });
    CAPTURE(counts.exact, counts.spilt, counts.impossible);
    CHECK(counts.exact > 50 * (counts.spilt + counts.impossible));
}
