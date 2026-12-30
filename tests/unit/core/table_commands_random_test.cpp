#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/model/validate.h"
#include "core/model/walk.h"
#include "support/table_notation.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The commands for rows and columns against a model that knows no spans, gaps or marks: only a rectangle of
// grid positions, and which cell and which merged area covers each.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::table_commands_random {

namespace {

// --- The model

struct Square {
    enum class Kind : std::uint8_t { Cell, Empty, Outside }; // Empty: gridBefore or gridAfter

    Kind kind = Kind::Outside;
    std::uint64_t cell = 0; // one number for all squares of a cell; its content is found by it
    std::uint64_t area = 0; // one number for all cells of a vertical merge

    friend bool operator==(const Square&, const Square&) = default;
};
using Line = std::vector<Square>;
using Rectangle = std::vector<Line>;

bool isCell(const Square& square) { return square.kind == Square::Kind::Cell; }

Rectangle rectangleOf(const Table& table) {
    Rectangle result;
    for (const Ref<Row>& row : table.rows) {
        Line line(row->props->gridBefore.value_or(0), {Square::Kind::Empty, 0, 0});
        for (const Ref<Cell>& each : row->cells) {
            const std::size_t at = line.size();
            Square square{Square::Kind::Cell, each->id.value, each->id.value};
            if (each->props->verticalMerge == VerticalMerge::Continue)
                square.area = result.back().at(at).area;
            line.insert(line.end(), each->props->gridSpan.value_or(1), square);
        }
        line.insert(line.end(), row->props->gridAfter.value_or(0), {Square::Kind::Empty, 0, 0});
        line.resize(table.grid.size());
        result.push_back(std::move(line));
    }
    return result;
}

// The same with other numbers: the cells count from 1 in reading order, and an area has the number of its
// first cell. New cells have no number to compare, so `known` gets those that are there, by their number.
Rectangle normal(const Rectangle& rectangle, const std::set<std::uint64_t>& old,
                 std::vector<std::uint64_t>& known) {
    std::map<std::uint64_t, std::uint64_t> cells;
    std::map<std::uint64_t, std::uint64_t> areas;
    Rectangle result = rectangle;
    for (Line& line : result) {
        for (Square& square : line) {
            if (!isCell(square))
                continue;
            const auto [cell, isNew] = cells.try_emplace(square.cell, cells.size() + 1);
            if (isNew)
                known.push_back(old.contains(square.cell) ? square.cell : 0);
            square.cell = cell->second;
            square.area = areas.try_emplace(square.area, square.cell).first->second;
        }
    }
    return result;
}

struct Span {
    std::size_t first = 0, end = 0;

    void add(std::size_t index) {
        first = first == end ? index : std::min(first, index);
        end = std::max(end, index + 1);
    }
};
struct Touched {
    Span rows, columns;
    bool isOneArea = false;
};

Touched touchedIn(const Rectangle& rectangle, std::uint64_t anchor, std::uint64_t head) {
    Touched result;
    std::set<std::uint64_t> areas;
    for (const std::uint64_t cell : {anchor, head}) {
        std::uint64_t area = 0;
        for (const Line& line : rectangle)
            for (const Square& square : line)
                area = square.cell == cell ? square.area : area;
        for (std::size_t row = 0; row < rectangle.size(); ++row)
            for (std::size_t column = 0; column < rectangle[row].size(); ++column)
                if (isCell(rectangle[row][column]) && rectangle[row][column].area == area) {
                    result.rows.add(row);
                    result.columns.add(column);
                }
        areas.insert(area);
    }
    result.isOneArea = areas.size() == 1;
    return result;
}

enum class Edit : std::uint8_t { Above, Below, DeleteRows, Left, Right, DeleteColumns };
// Deleting rows twice as often: only that hands the start of a merge on.
constexpr std::array edits{Edit::Above, Edit::Below, Edit::DeleteRows,   Edit::DeleteRows,
                           Edit::Left,  Edit::Right, Edit::DeleteColumns};

class Model {
public:
    explicit Model(Rectangle start) : rectangle(std::move(start)) {}

    Rectangle rectangle;
    std::size_t caretRow = 0, caretColumn = 0; // where the caret goes, or as near to it as there is a cell

    // The number of the cell that shows there, if any is left.
    std::uint64_t cellWithCaret() const {
        std::size_t best = rectangle.size();
        for (std::size_t row = 0; row < rectangle.size(); ++row) {
            const auto distance = [this](std::size_t each) {
                return each < caretRow ? 2 * (caretRow - each)
                                       : 2 * (each - caretRow) - (each > caretRow ? 1 : 0);
            }; // of two rows as near the lower one
            if (std::ranges::any_of(rectangle[row], isCell) &&
                (best == rectangle.size() || distance(row) < distance(best)))
                best = row;
        }
        if (best == rectangle.size())
            return 0;
        const Line& line = rectangle[best];
        std::size_t column = std::min(caretColumn, line.size() - 1);
        while (column > 0 && !isCell(line[column]))
            --column;
        while (!isCell(line[column]))
            ++column;
        for (const Line& each : rectangle)
            if (isCell(each[column]) && each[column].area == line[column].area)
                return each[column].cell;
        return 0;
    }

    void apply(Edit edit, const Touched& touched) {
        const Span& rows = touched.rows;
        const Span& columns = touched.columns;
        const std::size_t newRows = touched.isOneArea ? 1 : rows.end - rows.first;
        const std::size_t newColumns = touched.isOneArea ? 1 : columns.end - columns.first;
        caretRow = edit == Edit::Below ? rows.end : rows.first;
        caretColumn = edit == Edit::Right ? columns.end : columns.first;
        switch (edit) {
        case Edit::Above:
            insertRows(rows.first, rows.first, newRows);
            break;
        case Edit::Below:
            insertRows(rows.end, rows.end - 1, newRows);
            break;
        case Edit::Left:
            insertColumns(columns.first, columns.first, newColumns);
            break;
        case Edit::Right:
            insertColumns(columns.end, columns.end - 1, newColumns);
            break;
        case Edit::DeleteRows:
            rectangle.erase(rectangle.begin() + static_cast<std::ptrdiff_t>(rows.first),
                            rectangle.begin() + static_cast<std::ptrdiff_t>(rows.end));
            break;
        case Edit::DeleteColumns:
            for (Line& line : rectangle) {
                const bool hadCells = std::ranges::any_of(line, isCell);
                line.erase(line.begin() + static_cast<std::ptrdiff_t>(columns.first),
                           line.begin() + static_cast<std::ptrdiff_t>(columns.end));
                if (hadCells && std::ranges::none_of(line, isCell))
                    line.clear();
            }
            caretRow -= static_cast<std::size_t>(std::count(
                rectangle.begin(), rectangle.begin() + static_cast<std::ptrdiff_t>(rows.first), Line()));
            std::erase_if(rectangle, [](const Line& line) { return line.empty(); });
            break;
        }
        if (std::ranges::none_of(rectangle,
                                 [](const Line& line) { return std::ranges::any_of(line, isCell); }))
            rectangle.clear();
    }

private:
    void insertRows(std::size_t at, std::size_t like, std::size_t count) {
        for (; count > 0; --count) {
            Line line = rectangle.at(like);
            std::map<std::uint64_t, std::uint64_t> cells;
            for (std::size_t column = 0; column < line.size(); ++column) {
                Square& square = line[column];
                if (!isCell(square))
                    continue;
                square.cell = cells.try_emplace(square.cell, nextCell_ + cells.size()).first->second;
                const bool isInside = at > 0 && at < rectangle.size() && isCell(rectangle[at - 1][column]) &&
                                      rectangle[at - 1][column].area == rectangle[at][column].area;
                square.area = isInside ? rectangle[at][column].area : square.cell;
            }
            nextCell_ += cells.size();
            rectangle.insert(rectangle.begin() + static_cast<std::ptrdiff_t>(at), std::move(line));
            like += like >= at ? 1 : 0;
        }
    }

    void insertColumns(std::size_t at, std::size_t like, std::size_t count) {
        for (Line& line : rectangle) {
            Square added = line[like];
            const bool isInside = at > 0 && at < line.size() && line[at - 1] == line[at];
            for (std::size_t i = 0; i < count; ++i) {
                if (isCell(added) && !isInside)
                    added.cell = added.area = nextCell_++;
                line.insert(line.begin() + static_cast<std::ptrdiff_t>(at + i), added);
            }
        }
    }

    std::uint64_t nextCell_ = 1'000'000;
};

// --- Random tables

class Random {
public:
    explicit Random(std::uint32_t seed) : random_(seed) {}

    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    // Up to 6 x 6, often with the cells of the row above, merged with them.
    std::u16string table() {
        const std::size_t columns = 1 + pick(6);
        std::u16string result;
        std::vector<std::u16string> above;
        for (std::size_t rows = 1 + pick(6); rows > 0; --rows) {
            std::vector<std::u16string> line; // without marks and letters
            if (!above.empty() && pick(6) > 0) {
                line = above;
            } else {
                for (std::size_t left = columns; left > 0;) {
                    const std::size_t width = pick(2) == 0 ? 1 : 1 + pick(left);
                    line.push_back(u"x" + std::u16string(width - 1, u'-'));
                    left -= width;
                }
                for (std::size_t gaps = pick(3) == 0 ? 1 + pick(2) : 0; gaps > 0; --gaps)
                    (pick(2) == 0 ? line.front() : line.back()).front() = u'.';
                if (pick(6) == 0)
                    line.pop_back(); // a shorter row
            }
            if (!result.empty())
                result += u'/';
            for (std::size_t i = 0; i < line.size(); ++i) {
                std::u16string cell = line[i];
                if (cell.front() == u'.') {
                    cell.assign(cell.size(), u'.'); // the notation has one for each column
                } else {
                    cell.front() = nextLetter_++;
                    const bool isMergeable = i < above.size() && line == above && above[i].front() != u'.';
                    if (const std::size_t kind = pick(8); kind <= 2)
                        cell.insert(0, 1, u'_');
                    else if (kind <= 6 && isMergeable)
                        cell.insert(0, 1, u'^');
                }
                result += cell + u' ';
            }
            above = std::move(line);
        }
        return result;
    }

private:
    std::mt19937 random_;
    char16_t nextLetter_ = 0x4E00;
};

std::vector<BlockId> cellsOf(const Table& table) {
    std::vector<BlockId> result;
    for (const Ref<Row>& row : table.rows)
        for (const Ref<Cell>& each : row->cells)
            result.push_back(each->id);
    return result;
}

// The row and the column of the first square of a cell.
std::pair<std::size_t, std::size_t> placeOf(const Rectangle& rectangle, std::uint64_t cell) {
    for (std::size_t row = 0; row < rectangle.size(); ++row)
        for (std::size_t column = 0; column < rectangle[row].size(); ++column)
            if (isCell(rectangle[row][column]) && rectangle[row][column].cell == cell)
                return {row, column};
    return {};
}

Ref<Cell> findCell(const Table& table, BlockId id) {
    for (const Ref<Row>& row : table.rows)
        for (const Ref<Cell>& each : row->cells)
            if (each->id == id)
                return each;
    return nullptr;
}

// The cell that shows in the place of this one.
Ref<Cell> shownIn(const Table& table, BlockId id) {
    const Rectangle rectangle = rectangleOf(table);
    const auto [row, column] = placeOf(rectangle, id.value);
    return findCell(table, {rectangle.at(row).at(column).area});
}

std::u16string textIn(const BlockList& blocks) {
    std::u16string result;
    walk(blocks, [&result](BlockId /*blockId*/, const Paragraph* paragraph) {
        if (paragraph)
            result += paragraph->text;
    });
    return result;
}

Edit mirrored(Edit edit) {
    return edit == Edit::Left ? Edit::Right : edit == Edit::Right ? Edit::Left : edit;
}

Result<Transaction> commandFor(Edit edit, const EditContext& context) {
    switch (edit) {
    case Edit::Above:
        return insertRows(context, RowSide::Above);
    case Edit::Below:
        return insertRows(context, RowSide::Below);
    case Edit::DeleteRows:
        return deleteRows(context);
    case Edit::Left:
        return insertColumns(context, ColumnSide::Left);
    case Edit::Right:
        return insertColumns(context, ColumnSide::Right);
    case Edit::DeleteColumns:
        return deleteColumns(context);
    }
    return Error{ErrorCode::InvalidArgument, "no such edit", {}};
}

// With one empty cell.
Table smallTable(std::uint64_t& nextId) {
    Paragraph content;
    content.id = {nextId++};
    Cell cell;
    cell.id = {nextId++};
    cell.children = blocks(content);
    Row row;
    row.id = {nextId++};
    row.cells.push_back(ref(std::move(cell)));
    Table result;
    result.id = {nextId++};
    result.grid = {100};
    result.rows.push_back(ref(std::move(row)));
    return result;
}

// The case with columns of any width, with cells as wide as those, sometimes from right to left, and with a
// table at the start of some cells.
tables::Case varied(tables::Case start, Random& random) {
    std::vector<Emu> grid(tables::tableOf(start.document).grid.size());
    for (Emu& width : grid)
        width = 1 + static_cast<Emu>(random.pick(5000));
    std::uint64_t nextId = 10'000;
    return tables::withWidths(tables::withTable(std::move(start),
                                                [&](Table& table) {
                                                    if (random.pick(3) == 0)
                                                        table.props =
                                                            ref(only(&TableProps::rightToLeft, true));
                                                    for (std::size_t i = 0; i < table.rows.size(); ++i)
                                                        tables::changeRow(table, i, [&](Row& row) {
                                                            for (Ref<Cell>& each : row.cells) {
                                                                if (random.pick(4) > 0)
                                                                    continue;
                                                                const Table inner = smallTable(nextId);
                                                                Cell cell = *each;
                                                                cell.children = cell.children.insert(
                                                                    0, std::vector<Block>{ref(inner)});
                                                                each = ref(std::move(cell));
                                                            }
                                                        });
                                                }),
                              grid);
}

Emu sum(const std::vector<Emu>& widths) { return std::accumulate(widths.begin(), widths.end(), Emu{0}); }

} // namespace

TEST_CASE("rows and columns cover the squares of the grid that a plain rectangle says") {
    std::map<std::string, int> seen; // so that the interesting cases are not rare
    for (std::uint32_t seed = 1; seed <= 3500; ++seed) {
        Random random(seed);
        const tables::Case start = varied(tables::parse(random.table()), random);
        INFO("seed " << seed << ": " << tables::print(start.document, start.selection));
        const std::vector<Violation> violations = validate(start.document);
        REQUIRE(violations.empty());
        const Table before = tables::tableOf(start.document);
        const std::vector<BlockId> cells = cellsOf(before);
        if (cells.empty())
            continue;
        const BlockId anchor = cells[random.pick(cells.size())];
        const BlockId head = random.pick(2) == 0 ? anchor : cells[random.pick(cells.size())];
        const auto placeIn = [&before](BlockId cell) {
            return Position{tables::contentOf(*findCell(before, cell)).id, 0};
        };
        const Edit edit = edits.at(random.pick(edits.size()));

        Model model(rectangleOf(before));
        const Touched touched = touchedIn(model.rectangle, anchor.value, head.value);
        const bool isMirrored = before.props->rightToLeft == true;
        model.apply(isMirrored ? mirrored(edit) : edit, touched);

        Editor editor(start.document);
        REQUIRE(editor.setSelection({placeIn(anchor), placeIn(head)}).ok());
        const std::optional<TableArea> found = touchedArea(editor.document(), editor.selection());
        REQUIRE(found);
        const TableArea area = found.value_or(TableArea());
        CAPTURE(static_cast<int>(edit), anchor.value, head.value, area.firstRow, area.endRow,
                area.firstColumn, area.endColumn);
        CHECK((area.firstRow == touched.rows.first && area.endRow == touched.rows.end));
        CHECK((area.firstColumn == touched.columns.first && area.endColumn == touched.columns.end));

        const Result<Transaction> transaction = commandFor(edit, editor.context());
        REQUIRE(transaction.ok());
        CHECK(transaction.value().steps.size() <= 2);
        REQUIRE(editor.run(transaction.value()).ok());
        INFO("after: " << tables::print(editor.document(), editor.selection()));
        CHECK(validate(editor.document()).empty());
        if (body(editor.document()).size() == 2) {
            CHECK(model.rectangle.empty());
            CHECK(editor.selection().head == Position{{3}, 0});
            ++seen["no table left"];
        } else {
            const Table& after = tables::tableOf(editor.document());
            std::set<std::uint64_t> old;
            for (const BlockId id : cells)
                old.insert(id.value);
            std::vector<std::uint64_t> expectedCells;
            std::vector<std::uint64_t> actualCells;
            const Rectangle expected = normal(model.rectangle, old, expectedCells);
            const Rectangle actual = normal(rectangleOf(after), old, actualCells);
            REQUIRE(actual.size() == expected.size());
            for (std::size_t row = 0; row < actual.size(); ++row) {
                INFO("row " << row);
                CHECK(actual[row] == expected[row]);
            }
            CHECK(actualCells == expectedCells);
            // What was there has its content, hidden or not. A merge keeps what it shows.
            const bool isInsertion = edit != Edit::DeleteRows && edit != Edit::DeleteColumns;
            CHECK(tables::areWidthsOfGrid({editor.document(), {}}));
            if (isInsertion)
                CHECK(sum(after.grid) == sum(before.grid));
            // A new cell has another number in the model, but the same place.
            const std::uint64_t caretCell = model.cellWithCaret();
            REQUIRE(caretCell != 0);
            const auto [caretRow, caretColumn] = placeOf(model.rectangle, caretCell);
            const Rectangle squares = rectangleOf(after);
            const Ref<Cell> withCaret = findCell(after, {squares.at(caretRow).at(caretColumn).cell});
            REQUIRE(withCaret);
            CHECK(editor.selection().head == Position{tables::contentOf(*withCaret).id, 0});
            CHECK(editor.selection().anchor == editor.selection().head);
            ++seen[withCaret->children.size() > 1 ? "caret behind a nested table" : "caret"];
            if (isMirrored && (edit == Edit::Left || edit == Edit::Right))
                ++seen["columns from right to left"];
            if (isInsertion && touched.isOneArea &&
                std::max(touched.rows.end - touched.rows.first, touched.columns.end - touched.columns.first) >
                    1)
                ++seen["insertions beside a merged cell"];
            for (const BlockId id : cellsOf(after)) {
                const Ref<Cell> was = findCell(before, id);
                const Ref<Cell> now = findCell(after, id);
                const bool isStartNow = was && continues(*was) && !continues(*now);
                if (was && !(isStartNow && edit == Edit::DeleteRows))
                    CHECK(sharesNodes(was->children, now->children));
                else if (was) // what the merge showed, and behind it what was hidden there
                    CHECK(textIn(now->children) ==
                          textIn(shownIn(before, id)->children) + textIn(was->children));
                else
                    CHECK(get<Paragraph>(now->children, 0).text.empty());
                seen["merges that start in another cell"] +=
                    was && was->props->verticalMerge == VerticalMerge::Continue &&
                            now->props->verticalMerge == VerticalMerge::Start
                        ? 1
                        : 0;
                seen["wider or narrower cells"] +=
                    was && was->props->gridSpan != now->props->gridSpan ? 1 : 0;
                seen["new cells inside a merge"] +=
                    !was && now->props->verticalMerge == VerticalMerge::Continue ? 1 : 0;
            }
        }
        const Document changed = editor.document();
        REQUIRE(editor.undo());
        CHECK(editor.document() == start.document);
        REQUIRE(editor.redo());
        CHECK(editor.document() == changed);
    }
    for (const char* each : {"no table left", "merges that start in another cell", "wider or narrower cells",
                             "new cells inside a merge", "caret behind a nested table",
                             "columns from right to left", "insertions beside a merged cell"}) {
        INFO(each);
        CHECK(seen[each] >= 100);
    }
}

} // namespace de::test::table_commands_random
