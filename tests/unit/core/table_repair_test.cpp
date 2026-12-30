#include "core/commands/table_grid.h"
#include "core/commands/tables.h"

#include "core/model/validate.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::table_repair {

namespace {

// A cell with this text, span and merge: "start", "more" or none.
Cell merged(std::u16string text, std::uint32_t span, std::optional<VerticalMerge> merge) {
    Cell result = cell(p(std::move(text)));
    CellProps props = only(&CellProps::gridSpan, span);
    props.verticalMerge = merge;
    result.props = ref(props);
    return result;
}

std::optional<VerticalMerge> mergeOf(const Ref<Row>& line, std::size_t index) {
    return line->cells.at(index)->props->verticalMerge;
}

constexpr auto start = VerticalMerge::Start;
constexpr auto more = VerticalMerge::Continue;

} // namespace

TEST_CASE("a merged cell without a cell above starts its own merge and keeps its content") {
    Table broken = table(row(merged(u"a", 1, more), merged(u"b", 1, start)),
                         row(merged(u"c", 1, more), merged(u"d", 2, more)));
    broken.grid.assign(3, fromPoints(10));
    const Ref<Table> repaired = repairTable(ref(broken));
    CHECK(mergeOf(repaired->rows[0], 0) == start);
    CHECK(mergeOf(repaired->rows[1], 0) == more);
    CHECK(mergeOf(repaired->rows[1], 1) == start); // another span than the one above
    CHECK(get<Paragraph>(repaired->rows[1]->cells[1]->children, 0).text == u"d");
    CHECK(repaired->grid == broken.grid);
    CHECK(validate(doc(*repaired, p())).empty());
}

TEST_CASE("a grid that is too narrow is extended, and a cell spans at least one column") {
    Table broken = table(row(merged(u"a", 2, {}), merged(u"b", 0, {})), row(merged(u"c", 1, {})));
    Row last = *broken.rows[1];
    last.props = ref(only(&RowProps::gridBefore, 3));
    broken.rows[1] = ref(last);
    broken.grid = {fromPoints(10), fromPoints(20)};
    const Ref<Table> repaired = repairTable(ref(broken));
    CHECK(repaired->grid == std::vector<Emu>{fromPoints(10), fromPoints(20), fromPoints(20), fromPoints(20)});
    CHECK(validate(doc(*repaired, p())).empty());
}

TEST_CASE("a table that keeps rule 5 stays the same node") {
    const Ref<Table> good = ref(table(row(merged(u"a", 1, start)), row(merged(u"b", 1, more))));
    CHECK(repairTable(good) == good);
}

TEST_CASE("when the row goes in which a merge starts, its next cell starts it") {
    using Merges = std::vector<std::optional<VerticalMerge>>;
    // The merges of the first cells in the rows that stay. These have the content that they had, but where a
    // merge starts now, what it showed before comes first.
    const auto merges = [](const Table& whole, const std::vector<bool>& isGoing) {
        REQUIRE(validate(doc(whole, p())).empty());
        Merges result;
        std::u16string left;
        std::u16string expected;
        Table rest = whole;
        DroppedParagraphs dropped;
        rest.rows = withoutRows(whole.rows, isGoing, dropped);
        for (const Ref<Row>& line : rest.rows) {
            result.push_back(mergeOf(line, 0));
            left += get<Paragraph>(line->cells[0]->children, 0).text;
        }
        for (std::size_t i = 0; i < isGoing.size(); ++i) {
            if (isGoing[i])
                continue;
            const auto at = [&isGoing](std::size_t row) {
                return isGoing.begin() + static_cast<std::ptrdiff_t>(row);
            };
            const std::size_t top = mergedRows(whole.rows, i, 0).first;
            const bool isStart = std::all_of(at(top), at(i), [](bool value) { return value; });
            expected += get<Paragraph>(whole.rows[isStart ? top : i]->cells[0]->children, 0).text;
        }
        CHECK(left == expected);
        CHECK(validate(doc(rest, p())).empty());
        return result;
    };
    const auto column = [](std::optional<VerticalMerge> first, std::optional<VerticalMerge> second,
                           std::optional<VerticalMerge> third, std::optional<VerticalMerge> fourth) {
        return table(row(merged(u"0", 1, first)), row(merged(u"1", 1, second)), row(merged(u"2", 1, third)),
                     row(merged(u"3", 1, fourth)));
    };
    const Table marked = column({}, start, more, more);
    CHECK(merges(marked, {false, true, false, false}) == Merges{{}, start, more});
    CHECK(merges(marked, {false, true, true, false}) == Merges{{}, start});
    CHECK(merges(marked, {false, false, true, false}) == Merges{{}, start, more});
    CHECK(merges(marked, {true, false, false, false}) == Merges{start, more, more});
    CHECK(merges(marked, {true, true, true, true}).empty());

    // A cell without a mark starts a merge as well if the next one continues it.
    const Table unmarked = column({}, {}, more, more);
    CHECK(merges(unmarked, {false, true, false, false}) == Merges{{}, start, more});
    CHECK(merges(unmarked, {false, true, true, false}) == Merges{{}, start});
    CHECK(merges(unmarked, {false, false, true, false}) == Merges{{}, {}, more});
    CHECK(merges(column(start, more, {}, more), {false, false, true, false}) == Merges{start, more, start});

    // Only a cell in the same columns is lost: beside it and with another width nothing changes.
    const auto shifted = [](Row line, std::uint32_t before, std::uint32_t after) {
        RowProps props;
        props.gridBefore = before;
        props.gridAfter = after;
        line.props = ref(props);
        return line;
    };
    Table spans =
        table(row(merged(u"0", 2, start), merged(u"a", 1, start)), shifted(row(merged(u"1", 2, more)), 0, 1),
              row(merged(u"2", 2, more), merged(u"b", 1, {})));
    spans.grid.assign(3, fromPoints(10));
    CHECK(merges(spans, {false, true, false}) == Merges{start, more});
    CHECK(merges(spans, {true, false, false}) == Merges{start, more});
    Table indented = table(shifted(row(merged(u"0", 1, {})), 1, 1), shifted(row(merged(u"1", 1, {})), 1, 1),
                           shifted(row(merged(u"2", 1, more)), 1, 1));
    indented.grid.assign(3, fromPoints(10));
    CHECK(merges(indented, {false, true, false}) == Merges{{}, start});
    CHECK(merges(indented, {true, false, false}) == Merges{{}, more});
    // The cell that is lost was in other columns than the one below it, which goes on from further up.
    Table second =
        table(row(merged(u"0", 1, {}), merged(u"a", 1, {})), row(merged(u"1", 1, {}), merged(u"b", 1, more)),
              row(merged(u"2", 1, {}), merged(u"c", 1, more)));
    DroppedParagraphs dropped;
    const std::vector<Ref<Row>> rest = withoutRows(second.rows, {false, true, false}, dropped);
    CHECK(mergeOf(rest.at(1), 1) == more);
    CHECK(mergeOf(rest.at(1), 0) == std::nullopt);
}

} // namespace de::test::table_repair
