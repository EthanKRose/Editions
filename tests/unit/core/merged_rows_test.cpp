#include "core/commands/resolve_revisions.h"
#include "core/commands/tables.h"
#include "core/edit/editor.h"
#include "support/slices.h"
#include "support/table_notation.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <utility>

// Deleting the first row of a merged cell: what the cell shows stays.
namespace de::test::merged_rows {

TEST_CASE("what a merged cell shows stays with all that is on it when its first row is deleted") {
    // The cells of the first row are 5 and 7, the hidden one is 10, each with the paragraph of the next ID.
    for (const bool isTracking : {false, true}) {
        CAPTURE(isTracking);
        tables::Case start = tables::parse(u"_a @b / ^* d / ^* f");
        start.document = withBookmark(start.document, 1, {{6}, 0}, {{6}, 1}, u"in");
        start.document = withBookmark(start.document, 2, {{8}, 0}, {{13}, 1}, u"over"); // from b to d
        start.document = withBookmark(start.document, 3, {{6}, 1}, {{8}, 1}, u"gone");
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setAuthor(u"Ann");
        editor.setTracking(isTracking);
        REQUIRE(editor.run(deleteRows(editor.context())).ok());
        if (isTracking) {
            CHECK(tables::print(editor.document(), {}) == "~: _a b / ^* d / ^* f");
            const Paragraph& shown = tables::contentOf(*tables::tableOf(editor.document()).rows[0]->cells[0]);
            CHECK_FALSE(shown.runs.front().marks); // it does not go with the row
            CHECK_FALSE(shown.mark.marks);
            REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
        }
        CHECK(tables::print(editor.document(), {}) == "_a d / ^* f");
        const Table& table = tables::tableOf(editor.document());
        CHECK(table.rows[0]->cells[0]->children.size() == 1);
        CHECK(blockId(table.rows[0]->cells[0]->children.at(0)) == BlockId{6});
        const AnchorTable& anchors = *editor.document().anchors;
        REQUIRE(anchors.find({1}));
        CHECK(anchors.find({1})->anchor == start.document.anchors->find({1})->anchor);
        REQUIRE(anchors.find({2}));
        CHECK(anchors.find({2})->anchor.end == Position{{13}, 1});
        while (editor.undo()) {
        }
        CHECK(editor.document() == start.document);
        while (editor.redo()) {
        }
        CHECK(tables::print(editor.document(), {}) == "_a d / ^* f");
    }
}

TEST_CASE("deleting all rows of a merged cell with tracking marks its text") {
    const tables::Case start = tables::parse(u"@_a b / ^c d / e f");
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    editor.setTracking(true);
    REQUIRE(editor.run(deleteRows(editor.context())).ok());
    const Table& table = tables::tableOf(editor.document());
    for (const std::size_t row : {0U, 1U})
        for (const Ref<Cell>& cell : table.rows[row]->cells)
            CHECK(tables::contentOf(*cell).runs.front().marks);
}

TEST_CASE("hidden text of a cell that starts a merge comes behind the text that showed") {
    const tables::Case start = tables::parse(u"_a @b / ^c d");
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());
    REQUIRE(editor.run(deleteRows(editor.context())).ok());
    const BlockList& left = tables::tableOf(editor.document()).rows[0]->cells[0]->children;
    REQUIRE(left.size() == 2);
    CHECK(get<Paragraph>(left, 0).text == u"a");
    CHECK(get<Paragraph>(left, 1).text == u"c");
}

TEST_CASE("a range that is in the other order once the text of a merged cell moved covers all it touched") {
    // From a in the second column to c in the first one of the next row, which comes first then.
    tables::Case start = tables::parse(u"@x _a / c ^* / e f");
    start.document = withBookmark(start.document, 1, {{8}, 0}, {{11}, 1}, u"over");
    for (const bool isTracking : {false, true}) {
        CAPTURE(isTracking);
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(isTracking);
        REQUIRE(editor.run(deleteRows(editor.context())).ok());
        if (isTracking)
            REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
        CHECK(tables::print(editor.document(), {}) == "c _a / e f");
        const std::optional<AnchorRecord> over = editor.document().anchors->find({1});
        REQUIRE(over);
        CHECK(over->anchor.start == Position{{11}, 0});
        CHECK(over->anchor.end == Position{{8}, 1});
    }
}

TEST_CASE("a field that the text of a merged cell would turn around loses its markers, but no text") {
    // It begins in the merged cell and ends in the first cell of the next row, which comes first then.
    Marked start = parse(u"T({x^}|{a<1b} / {c=1d>1e}|{}) {}");
    Table table = get<Table>(body(start.document), 0);
    for (const auto& [row, merge] : {std::pair(std::size_t{0}, VerticalMerge::Start),
                                     std::pair(std::size_t{1}, VerticalMerge::Continue)})
        tables::changeRow(table, row, [merge](Row& line) {
            Cell cell = *line.cells.at(1);
            CellProps props;
            props.verticalMerge = merge;
            cell.props = ref(props);
            line.cells.at(1) = ref(std::move(cell));
        });
    start.document = withBody(start.document, body(start.document).replace(0, ref(std::move(table))));
    for (const bool isTracking : {false, true}) {
        CAPTURE(isTracking);
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(isTracking);
        REQUIRE(editor.run(deleteRows(editor.context())).ok());
        if (isTracking)
            REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
        CHECK(print(editor.document(), {}) == "T({cde} | {ab}) {}");
        while (editor.undo()) {
        }
        CHECK(editor.document() == start.document);
    }
}

TEST_CASE("an anchor in a hidden empty paragraph stays in its cell, before the text that comes there") {
    tables::Case start = tables::parse(u"_a @b / ^* d");
    // From the hidden cell, whose paragraph is 11, to d.
    start.document = withBookmark(start.document, 1, {{11}, 0}, {{13}, 1}, u"mark");
    for (const bool isTracking : {false, true}) {
        CAPTURE(isTracking);
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(isTracking);
        REQUIRE(editor.run(deleteRows(editor.context())).ok());
        if (isTracking)
            REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
        const std::optional<AnchorRecord> mark = editor.document().anchors->find({1});
        REQUIRE(mark);
        CHECK(mark->anchor.start == Position{{6}, 0});
        CHECK(mark->anchor.end == Position{{13}, 1});
    }
}

} // namespace de::test::merged_rows
