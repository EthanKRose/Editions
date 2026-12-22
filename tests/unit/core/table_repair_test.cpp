#include "core/commands/tables.h"

#include "core/model/validate.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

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
    const Table whole = table(row(cell(p(u"0"))), row(merged(u"1", 1, start)), row(merged(u"2", 1, more)),
                              row(merged(u"3", 1, more)));
    const auto merges = [&whole](const std::vector<bool>& isGoing) {
        std::vector<std::optional<VerticalMerge>> result;
        for (const Ref<Row>& line : withoutRows(whole.rows, isGoing))
            result.push_back(mergeOf(line, 0));
        return result;
    };
    using Merges = std::vector<std::optional<VerticalMerge>>;
    CHECK(merges({false, true, false, false}) == Merges{{}, start, more});
    CHECK(merges({false, true, true, false}) == Merges{{}, start});
    CHECK(merges({false, false, true, false}) == Merges{{}, start, more});
    CHECK(merges({true, false, false, false}) == Merges{start, more, more});
    CHECK(merges({true, true, true, true}).empty());
}

} // namespace de::test::table_repair
