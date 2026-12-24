#include "support/steps.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

constexpr StoryId bodyId{1};

template <class Node> Ref<Node> withId(std::uint64_t id, Node node) {
    node.id = {id};
    return ref(std::move(node));
}

Ref<OpaqueXml> xml(std::string text) { return ref(OpaqueXml{std::move(text), {}, {}, {}, {}}); }

// One of each kind: 1 text, 2 table(3 row(4 cell(5), 6 cell(7)), 8 row(9 cell(10))), 11 wrapper(12, 13),
// 14 contents(15), 16 opaque, 17 text; story 2: 18.
Document sample() {
    return doc(p(u"one"), table(row(cell(p(u"a")), cell(p(u"bb"))), row(cell(p(u"ccc")))),
               wrapper(p(u"in"), p(u"side")), contents(p(u"entry")), opaque(), p(u"last"),
               story(StoryKind::Header, p(u"header")));
}

ReplaceChildren remove(ParentId parent, std::size_t index, std::size_t count = 1) {
    return {parent, index, count, {}, {}};
}
ReplaceChildren insert(ParentId parent, std::size_t index, Children children) {
    return {parent, index, 0, std::move(children), {}};
}
template <class... Nodes> std::vector<Block> list(Nodes... nodes) { return {Block(std::move(nodes))...}; }

// Only applies the step: the result need not be valid.
Applied applyOnly(Document& document, const Step& step) {
    Result<Applied> result = applyStep(document, step);
    REQUIRE(result.ok());
    return result.value();
}

// Checks one position backwards, from the document after the step to the one before.
void checkBack(const Applied& applied, Position from, Position to, bool deleted) {
    CHECK(applied.mapping.inverted().map(from, Gravity::Before) == Mapped{to, deleted});
    CHECK(applied.mapping.inverted().map(from, Gravity::After) == Mapped{to, deleted});
}

} // namespace

// --- SetBlockAttrs

TEST_CASE("every kind of node gets new attributes, keeps its children, and undo restores the pointers") {
    const auto info = ref(RevisionInfo{u"Ann", "2026"});
    const auto marks = ref(RevisionMarks{ChangeMark{info, {}}, {}, {}});
    const Document before = sample();

    Document d = before;
    ParagraphAttrs paragraphAttrs;
    paragraphAttrs.props = ref(only(&ParagraphProps::style, std::string("Title")));
    paragraphAttrs.propsChange = ref(PropsChange<ParagraphProps>{info, ref(ParagraphProps{})});
    paragraphAttrs.mark = {ref(bold()), marks, ref(SectionProps{})};
    checkIdentity(apply(d, SetBlockAttrs{{1}, paragraphAttrs}), {1}, 3);
    const Paragraph& first = get<Paragraph>(body(d), 0);
    CHECK(first.text == u"one");
    CHECK(first.runs == get<Paragraph>(body(before), 0).runs);
    CHECK(first.props == paragraphAttrs.props);
    CHECK(first.propsChange == paragraphAttrs.propsChange);
    CHECK(first.mark == paragraphAttrs.mark);
    CHECK(sameNode(body(d).at(1), body(before).at(1)));

    const Table& oldTable = get<Table>(body(before), 1);
    const TableAttrs tableAttrs{
        ref(TableProps{}), ref(PropsChange<TableProps>{info, ref(TableProps{})}), {1, 2, 3}};
    apply(d, SetBlockAttrs{{2}, tableAttrs});
    const Table& newTable = get<Table>(body(d), 1);
    CHECK(newTable.id == BlockId{2});
    CHECK(newTable.props == tableAttrs.props);
    CHECK(newTable.propsChange == tableAttrs.propsChange);
    CHECK(newTable.grid == tableAttrs.grid);
    CHECK(newTable.rows == oldTable.rows);

    const RowAttrs rowAttrs{
        ref(RowProps{}), marks, ref(PropsChange<RowProps>{info, ref(RowProps{})}), {xml("<row/>")}};
    apply(d, SetBlockAttrs{{3}, rowAttrs});
    const Row& newRow = *get<Table>(body(d), 1).rows[0];
    CHECK(newRow.id == BlockId{3});
    CHECK(newRow.props == rowAttrs.props);
    CHECK(newRow.marks == marks);
    CHECK(newRow.propsChange == rowAttrs.propsChange);
    CHECK(newRow.shells == rowAttrs.shells);
    CHECK(newRow.cells == oldTable.rows[0]->cells);
    CHECK(get<Table>(body(d), 1).rows[1] == oldTable.rows[1]);

    const CellAttrs cellAttrs{
        ref(CellProps{}), marks, ref(PropsChange<CellProps>{info, ref(CellProps{})}), {xml("<cell/>")}};
    const Applied cellStep = apply(d, SetBlockAttrs{{6}, cellAttrs});
    checkIdentity(cellStep, {7}, 2);
    const Cell& newCell = *get<Table>(body(d), 1).rows[0]->cells[1];
    CHECK(newCell.id == BlockId{6});
    CHECK(newCell.props == cellAttrs.props);
    CHECK(newCell.marks == marks);
    CHECK(newCell.propsChange == cellAttrs.propsChange);
    CHECK(newCell.shells == cellAttrs.shells);
    CHECK(sharesNodes(newCell.children, oldTable.rows[0]->cells[1]->children));

    const WrapperAttrs wrapperAttrs{xml("<shell/>")};
    apply(d, SetBlockAttrs{{11}, wrapperAttrs});
    CHECK(get<Wrapper>(body(d), 2).shell == wrapperAttrs.shell);
    CHECK(sharesNodes(get<Wrapper>(body(d), 2).children, get<Wrapper>(body(before), 2).children));

    const FieldBlockAttrs fieldAttrs{ref(FieldSpec{FieldKind::Toc, u"TOC \\h", {}, true})};
    const Applied fieldStep = apply(d, SetBlockAttrs{{14}, fieldAttrs});
    CHECK(get<FieldBlock>(body(d), 3).field == fieldAttrs.field);
    CHECK(sharesNodes(get<FieldBlock>(body(d), 3).children, get<FieldBlock>(body(before), 3).children));

    REQUIRE(applyStep(d, fieldStep.inverse).ok());
    CHECK(get<FieldBlock>(body(d), 3).field == get<FieldBlock>(body(before), 3).field);
}

TEST_CASE("attributes must be those of the node's kind, and none may be missing") {
    const Document d = sample();
    const std::vector<BlockAttrs> kinds{ParagraphAttrs{}, TableAttrs{},   RowAttrs{},
                                        CellAttrs{},      WrapperAttrs{}, FieldBlockAttrs{}};
    const std::vector<std::uint64_t> nodes{1, 2, 3, 4, 11, 14}; // of these kinds
    for (std::size_t kind = 0; kind < kinds.size(); ++kind) {
        for (std::size_t node = 0; node < nodes.size(); ++node) {
            INFO("node " << nodes[node] << ", attributes " << kind);
            CHECK(rejects(d, SetBlockAttrs{{nodes[node]}, kinds[kind]}) == (node != kind));
        }
        CHECK(rejects(d, SetBlockAttrs{{16}, kinds[kind]}));
        CHECK(rejects(d, SetBlockAttrs{{99}, kinds[kind]}));
        CHECK(rejects(d, SetBlockAttrs{{0}, kinds[kind]}));
    }

    ParagraphAttrs noMarkProps;
    noMarkProps.mark.props = nullptr;
    CHECK(rejects(d, SetBlockAttrs{{1}, ParagraphAttrs{nullptr, {}, {}}}));
    CHECK(rejects(d, SetBlockAttrs{{1}, noMarkProps}));
    CHECK(rejects(d, SetBlockAttrs{{2}, TableAttrs{nullptr, {}, {}}}));
    CHECK(rejects(d, SetBlockAttrs{{3}, RowAttrs{nullptr, {}, {}, {}}}));
    CHECK(rejects(d, SetBlockAttrs{{3}, RowAttrs{ref(RowProps{}), {}, {}, {nullptr}}}));
    CHECK(rejects(d, SetBlockAttrs{{4}, CellAttrs{nullptr, {}, {}, {}}}));
    CHECK(rejects(d, SetBlockAttrs{{4}, CellAttrs{ref(CellProps{}), {}, {}, {xml(""), nullptr}}}));
    CHECK(rejects(d, SetBlockAttrs{{11}, WrapperAttrs{nullptr}}));
    CHECK(rejects(d, SetBlockAttrs{{14}, FieldBlockAttrs{nullptr}}));
}

// --- ReplaceChildren

TEST_CASE("blocks are inserted, replaced and removed in every kind of parent, and undo is exact") {
    struct Parent {
        ParentId id = {};
        std::uint64_t first = 0; // the paragraph it starts with
    };
    const std::vector<Parent> parents{
        {StoryId{1}, 1}, {StoryId{2}, 18}, {BlockId{6}, 7}, {BlockId{11}, 12}, {BlockId{14}, 15}};
    for (const auto& [parent, first] : parents) {
        Document d = sample();
        const Document original = d;
        const Applied inserted = apply(d, insert(parent, 0, list(withId(30, p(u"x")), withId(31, p(u"y")))));
        CHECK(paragraph(d, 30).text == u"x");
        checkMap(inserted, {{first}, 1}, {{first}, 1});
        checkBack(inserted, {{31}, 1}, {{first}, 0}, true); // not out of the parent

        apply(d, ReplaceChildren{parent, 1, 1, list(withId(32, p(u"z"))), {}});
        CHECK_FALSE(paragraphsOf(d).contains({31}));
        const Applied removed = apply(d, remove(parent, 0));
        checkMap(removed, {{30}, 1}, {{32}, 0}, {{32}, 0}, true);
        apply(d, remove(parent, 0));
        CHECK(d == original);
    }
}

TEST_CASE("children go where the index says and the other ones stay shared") {
    Document d = sample();
    const Document before = d;
    apply(d, insert(bodyId, 2, list(withId(30, opaque()), withId(31, p()))));
    REQUIRE(body(d).size() == 8);
    CHECK(sameNode(body(d).at(1), body(before).at(1)));
    CHECK(blockId(body(d).at(2)) == BlockId{30});
    CHECK(blockId(body(d).at(3)) == BlockId{31});
    CHECK(sameNode(body(d).at(4), body(before).at(2)));
    CHECK(d.stories->find({2}) == before.stories->find({2}));
    apply(d, insert(bodyId, 8, list(withId(40, p(u"end")))));
    CHECK(blockId(body(d).back()) == BlockId{40});
}

TEST_CASE("undo of a removed table restores the very nodes, and its positions map to the fallback") {
    Document d = sample();
    const Document before = d;
    const Applied removed = apply(d, remove(bodyId, 1));
    CHECK(body(d).size() == 5);
    for (const std::uint64_t id : {5U, 7U, 10U})
        for (const std::uint32_t offset : {0U, 1U})
            checkMap(removed, {{id}, offset}, {{1}, 3}, {{1}, 3}, true);
    checkMap(removed, {{1}, 3}, {{1}, 3});
    checkMap(removed, {{12}, 1}, {{12}, 1});
    checkBack(removed, {{12}, 1}, {{12}, 1}, false);

    const Applied undone = applyOnly(d, removed.inverse);
    CHECK(sharesNodes(body(d), body(before)));
    checkMap(undone, {{5}, 1}, {{5}, 1});
    checkBack(undone, {{5}, 1}, {{1}, 3}, true);

    Mapping roundTrip = removed.mapping;
    roundTrip.append(undone.mapping);
    CHECK(roundTrip.map({{10}, 2}, Gravity::After) == Mapped{{{1}, 3}, true});
    CHECK(roundTrip.map({{17}, 2}, Gravity::After) == Mapped{{{17}, 2}, false});
}

TEST_CASE("rows and cells are inserted, removed and replaced") {
    Document d = sample();
    const Document before = d;
    const Table old = get<Table>(body(d), 1);

    const Applied removedRow = apply(d, remove(BlockId{2}, 0));
    CHECK(get<Table>(body(d), 1).rows == std::vector<Ref<Row>>{old.rows[1]});
    checkMap(removedRow, {{7}, 2}, {{1}, 3}, {{1}, 3}, true);
    REQUIRE(applyStep(d, removedRow.inverse).ok());
    CHECK(get<Table>(body(d), 1).rows == old.rows);

    Row added = row(cell(p(u"new")));
    added.cells = {withId(31, cell(*withId(32, p(u"new"))))};
    apply(d, insert(BlockId{2}, 1, std::vector{withId(30, added)}));
    REQUIRE(get<Table>(body(d), 1).rows.size() == 3);
    CHECK(get<Table>(body(d), 1).rows[1]->id == BlockId{30});
    CHECK(get<Table>(body(d), 1).rows[2] == old.rows[1]);

    const Applied removedCell = apply(d, remove(BlockId{3}, 1));
    CHECK(get<Table>(body(d), 1).rows[0]->cells == std::vector<Ref<Cell>>{old.rows[0]->cells[0]});
    checkMap(removedCell, {{7}, 0}, {{5}, 1}, {{5}, 1}, true); // the paragraph before is in another cell
    REQUIRE(applyStep(d, removedCell.inverse).ok());
    CHECK(get<Table>(body(d), 1).rows[0]->cells == old.rows[0]->cells);

    const Ref<Cell> other = withId(41, cell(*withId(42, p(u"other"))));
    apply(d, ReplaceChildren{BlockId{3}, 0, 2, std::vector{other}, {}});
    CHECK(get<Table>(body(d), 1).rows[0]->cells == std::vector{other});
    apply(d, remove(BlockId{2}, 0, 3)); // a table may lose all its rows; the command then removes it
    CHECK(get<Table>(body(d), 1).rows.empty());
}

TEST_CASE(
    "the fallback is the nearest paragraph in the container, before the removed children if there is one") {
    // 1 opaque, 2 table(3 row(4 cell(5, 6))), 7 opaque, 8 text, 9 wrapper(10, 11), 12; story 2: 13
    const Document d = doc(opaque(), table(row(cell(p(u"aa"), p(u"b")))), opaque(), p(u"text"),
                           wrapper(p(u"cc"), p(u"d")), p(u"end"), story(StoryKind::Header, p(u"header")));
    const auto goesTo = [&d](const Step& step, BlockId from) {
        Document copy = d;
        const Mapped mapped = applyOnly(copy, step).mapping.map({from, 0}, Gravity::Before);
        CHECK(mapped.deleted);
        return mapped.pos;
    };
    CHECK(goesTo(remove(bodyId, 3), {8}) == Position{{6}, 1});       // over an opaque block, into a cell
    CHECK(goesTo(remove(bodyId, 1), {6}) == Position{{8}, 0});       // nothing before: over the opaque one
    CHECK(goesTo(remove(bodyId, 0, 4), {8}) == Position{{10}, 0});   // into a container
    CHECK(goesTo(remove(BlockId{9}, 0), {10}) == Position{{11}, 0}); // not out of one with others in it
    CHECK(goesTo(remove(BlockId{4}, 0), {5}) == Position{{6}, 0});   // nothing before in the whole story
    CHECK(goesTo(remove(BlockId{2}, 0), {6}) == Position{{8}, 0});   // out of a table
    CHECK(goesTo(remove(bodyId, 5), {12}) == Position{{11}, 1});     // the last one inside
    const Block fresh = withId(30, wrapper(*withId(31, p(u"new"))));
    CHECK(goesTo(ReplaceChildren{bodyId, 1, 1, list(fresh), {}}, {5}) == Position{{8}, 0}); // not a new one
    CHECK(goesTo(ReplaceChildren{bodyId, 5, 1, list(fresh), {}}, {12}) == Position{{11}, 1});
}

TEST_CASE("positions of removed paragraphs stay in their cell or container while a paragraph is left there") {
    // 1 "a", 2 table(3 row(4 cell(5 table(6 row(7 cell(8 "b"))), 9 "c"), 10 cell(11 "d", 12 "e"))),
    // 13 wrapper(14 table(15 row(16 cell(17 "f"))), 18 "g"), 19
    const Document d =
        doc(p(u"a"), table(row(cell(table(row(cell(p(u"b")))), p(u"c")), cell(p(u"d"), p(u"e")))),
            wrapper(table(row(cell(p(u"f")))), p(u"g")), p());
    const Table& outer = get<Table>(body(d), 1);
    const auto with = [&outer](std::vector<Block> first, std::vector<Block> second) {
        Table result = outer;
        Row line = *outer.rows.at(0);
        for (std::size_t i = 0; i < 2; ++i) {
            Cell changed = *line.cells.at(i);
            changed.children = BlockList(i == 0 ? first : second);
            line.cells.at(i) = ref(std::move(changed));
        }
        result.rows.at(0) = ref(std::move(line));
        return Block(ref(std::move(result)));
    };
    const BlockList& one = outer.rows.at(0)->cells.at(0)->children;
    const BlockList& other = outer.rows.at(0)->cells.at(1)->children;
    {
        // What is before the cells, or in the one before, is nearer in the old order.
        Document copy = d;
        const Applied done =
            apply(copy, ReplaceChildren{bodyId, 1, 1, list(with({one.at(1)}, {other.at(1)}))});
        checkMap(done, {{8}, 1}, {{9}, 0}, {{9}, 0}, true);
        checkMap(done, {{11}, 1}, {{12}, 0}, {{12}, 0}, true);
        checkMap(done, {{12}, 1}, {{12}, 1});
    }
    {
        // Only one cell is changed: what is around it is not in the step.
        Document copy = d;
        const Applied done = apply(copy, remove(BlockId{10}, 0));
        checkMap(done, {{11}, 1}, {{12}, 0}, {{12}, 0}, true);
    }
    {
        // A cell where none of its paragraphs is left counts as the place of its table.
        Document copy = d;
        const Applied done = apply(
            copy, ReplaceChildren{bodyId, 1, 1, list(with({withId(30, p())}, {other.at(0), other.at(1)}))});
        checkMap(done, {{9}, 1}, {{1}, 1}, {{1}, 1}, true);
    }
    {
        Document copy = d;
        const Applied done = apply(copy, remove(BlockId{13}, 0));
        checkMap(done, {{17}, 1}, {{18}, 0}, {{18}, 0}, true);
    }
    {
        // Backwards, new ones stay in theirs too.
        Document copy = d;
        const Applied done =
            apply(copy, ReplaceChildren{bodyId, 1, 1,
                                        list(with({one.at(0), one.at(1)},
                                                  {withId(30, p(u"new")), other.at(0), other.at(1)}))});
        checkBack(done, {{30}, 1}, {{11}, 0}, true);
    }
    // A named fallback is taken as it is.
    Document copy = d;
    const Applied named = apply(copy, ReplaceChildren{BlockId{13}, 0, 1, {}, Position{{1}, 1}});
    checkMap(named, {{17}, 1}, {{1}, 1}, {{1}, 1}, true);
}

TEST_CASE("each removed paragraph falls back to its own nearest surviving one, so ranges keep their order") {
    // 1 "P", 2 "abc", 3 "gone", 4 "x", 5 "lost", 6 "end"
    const Document d = doc(p(u"P"), p(u"abc"), p(u"gone"), p(u"x"), p(u"lost"), p(u"end"));
    const auto at = [&d](std::size_t index) { return Block(body(d).at(index)); };
    {
        Document copy = d;
        const Applied done = apply(copy, ReplaceChildren{bodyId, 1, 2, list(at(1)), {}});
        checkMap(done, {{2}, 3}, {{2}, 3});
        checkMap(done, {{3}, 2}, {{2}, 3}, {{2}, 3}, true);
    }
    {
        // Two groups, one of them at a paragraph that is shorter now.
        Document copy = d;
        const Applied done = apply(copy, ReplaceChildren{bodyId, 1, 4, list(withId(2, p(u"a")), at(3)), {}});
        checkMap(done, {{3}, 0}, {{2}, 1}, {{2}, 1}, true);
        checkMap(done, {{5}, 4}, {{4}, 1}, {{4}, 1}, true);
        // Backwards, the ones that the undo brings are gone in the same way.
        const Applied undone = apply(copy, done.inverse);
        checkBack(undone, {{3}, 2}, {{2}, 1}, true);
        checkBack(undone, {{5}, 2}, {{4}, 1}, true);
    }
    {
        // New ones between survivors, backwards.
        Document copy = d;
        const Applied done =
            apply(copy, ReplaceChildren{bodyId,
                                        0,
                                        3,
                                        list(withId(30, p(u"n1")), at(0), withId(31, p(u"n2")), at(2),
                                             withId(32, p(u"n3"))),
                                        {}});
        checkBack(done, {{30}, 1}, {{1}, 0}, true); // nothing before it survives, so the next one
        checkBack(done, {{31}, 1}, {{1}, 1}, true);
        checkBack(done, {{32}, 1}, {{3}, 4}, true);
    }
    {
        // Survivors that changed places: the neighbour in the old order counts.
        Document copy = d;
        const Applied done = apply(copy, ReplaceChildren{bodyId, 1, 3, list(at(3), at(1)), {}});
        checkMap(done, {{3}, 1}, {{2}, 3}, {{2}, 3}, true);
    }
    Story story = *d.stories->body();
    story.blocks = BlockList(list(at(1), at(3), at(5)));
    Document copy = d;
    const Applied done = apply(copy, SetPart{SetStory{ref(story)}});
    checkMap(done, {{1}, 1}, {{2}, 0}, {{2}, 0}, true);
    checkMap(done, {{3}, 2}, {{2}, 3}, {{2}, 3}, true);
    checkMap(done, {{5}, 2}, {{4}, 1}, {{4}, 1}, true);
}

TEST_CASE("if no paragraph survives, all go to the start of the story's first new one") {
    Document d = doc(p(u"a"), p(u"b"));
    const Applied done =
        apply(d, ReplaceChildren{
                     bodyId, 0, 2, list(withId(30, wrapper(*withId(31, p(u"new")))), withId(32, p())), {}});
    checkMap(done, {{1}, 1}, {{31}, 0}, {{31}, 0}, true);
    checkMap(done, {{2}, 1}, {{31}, 0}, {{31}, 0}, true);
    checkBack(done, {{32}, 0}, {{1}, 0}, true);
}

TEST_CASE("without any other paragraph in the story there is no fallback") {
    Document d = doc(opaque(), p(u"a"), story(StoryKind::Header, p(u"header")));
    const Applied removed = applyOnly(d, remove(bodyId, 1)); // for validation to refuse, not for the step
    CHECK(removed.mapping.map({{2}, 1}, Gravity::Before) == Mapped{{}, true});
    CHECK(removed.mapping.map({{3}, 1}, Gravity::Before) == Mapped{{{3}, 1}, false});
}

TEST_CASE("the creator of a step can choose the fallback, which must exist in the story after it") {
    const Document d = doc(p(u"a\U0001F469"), p(u"gone"), p(u"after"), wrapper(p(u"in")), opaque(), p(u"end"),
                           story(StoryKind::Header, p(u"header")));
    const auto with = [](Position fallback) {
        return ReplaceChildren{bodyId, 1, 1, list(withId(30, p(u"new"))), fallback};
    };
    for (const Position& there : {Position{{3}, 5}, Position{{30}, 2}, Position{{5}, 1}, Position{{1}, 3}}) {
        Document copy = d;
        const Applied done = apply(copy, with(there));
        checkMap(done, {{2}, 1}, there, there, true);
        checkBack(done, {{30}, 1}, {{1}, 3}, true);
    }
    CHECK(rejects(d, with({{2}, 0})));  // removed
    CHECK(rejects(d, with({{99}, 0}))); // not there
    CHECK(rejects(d, with({})));
    CHECK(rejects(d, with({{4}, 0}))); // no paragraph
    CHECK(rejects(d, with({{6}, 0})));
    CHECK(rejects(d, with({{3}, 6}))); // past the end
    CHECK(rejects(d, with({{1}, 2}))); // inside a surrogate pair
    CHECK(rejects(d, with({{8}, 0}))); // in another story
}

TEST_CASE("blocks that are rebuilt in place keep their positions, as far as their text allows") {
    Document d = doc(p(u"a"), wrapper(p(u"same"), p(u"longer text"), p(u"short"), p(u"gone")), p(u"end"));
    const Document before = d;
    const Block rebuilt = withId(2, wrapper(*withId(30, p(u"new")), *withId(5, p(u"short and more")),
                                            *withId(4, p(u"longer")), *withId(3, p(u"same"))));
    const Applied done = apply(d, ReplaceChildren{bodyId, 1, 1, list(rebuilt), {}});
    checkIdentity(done, {3}, 4);
    checkIdentity(done, {4}, 6);
    checkMap(done, {{4}, 7}, {{4}, 6}, {{4}, 6}, true);
    checkMap(done, {{4}, 11}, {{4}, 6});
    checkIdentity(done, {5}, 5);
    checkMap(done, {{6}, 2}, {{5}, 14}, {{5}, 14}, true); // 5 was before it, with a shorter text
    checkBack(done, {{30}, 1}, {{5}, 0}, true);           // inside: 5 is the next one there
    checkBack(done, {{4}, 6}, {{4}, 6}, false);
    checkBack(done, {{5}, 5}, {{5}, 5}, false);
    checkBack(done, {{5}, 9}, {{5}, 5}, true);
    REQUIRE(applyStep(d, done.inverse).ok());
    CHECK(sharesNodes(body(d), body(before)));
}

TEST_CASE("an ID that returns on another kind of node keeps no position") {
    Document d = doc(p(u"a"), p(u"text"), p(u"end"));
    const Applied done = apply(d, ReplaceChildren{bodyId, 1, 1, list(withId(2, opaque())), {}});
    checkMap(done, {{2}, 1}, {{1}, 1}, {{1}, 1}, true);
    const Applied undone = apply(d, done.inverse);
    checkMap(undone, {{2}, 0}, {{1}, 1}, {{1}, 1}, true);
}

TEST_CASE("children must fit a parent that is there, and the range must lie in it") {
    const Document d = sample();
    const Children newBlock = list(withId(30, p()));
    const Children newRow = std::vector{withId(30, Row{})};
    const Children newCell = std::vector{withId(30, cell(*withId(31, p())))};
    const std::vector<std::pair<ParentId, int>> parents{
        {StoryId{1}, 0},  {StoryId{2}, 0},  {BlockId{2}, 1},  {BlockId{3}, 2},   {BlockId{4}, 0},
        {BlockId{11}, 0}, {BlockId{14}, 0}, {BlockId{1}, -1}, {BlockId{16}, -1}, {BlockId{99}, -1},
        {BlockId{0}, -1}, {StoryId{3}, -1}, {StoryId{0}, -1}};
    for (std::size_t i = 0; i < parents.size(); ++i) {
        INFO("parent " << i);
        const auto& [parent, kind] = parents[i];
        CHECK(rejects(d, insert(parent, 0, newBlock)) == (kind != 0));
        CHECK(rejects(d, insert(parent, 0, newRow)) == (kind != 1));
        CHECK(rejects(d, insert(parent, 0, newCell)) == (kind != 2));
        CHECK(rejects(d, remove(parent, 0, 0)) == (kind < 0)); // nothing for nothing
    }
    constexpr std::size_t huge = static_cast<std::size_t>(-1);
    CHECK(rejects(d, insert(bodyId, 7, newBlock)));
    CHECK(rejects(d, remove(bodyId, 6, 1)));
    CHECK(rejects(d, remove(bodyId, 5, 2)));
    CHECK(rejects(d, remove(bodyId, 1, huge)));
    CHECK(rejects(d, remove(bodyId, huge, 2)));
    CHECK(rejects(d, remove(BlockId{2}, 1, 2)));
    CHECK(rejects(d, insert(BlockId{3}, 3, newCell)));
}

TEST_CASE("no story, cell or container may be left empty") {
    const Document d = doc(p(), table(row(cell(p()))), wrapper(p()), contents(p()), p(),
                           story(StoryKind::Header, p())); // 2 table, 3 row, 4 cell, 6 wrapper, 8 contents
    CHECK(rejects(d, remove(StoryId{2}, 0)));
    CHECK(rejects(d, remove(bodyId, 0, 5)));
    for (const std::uint64_t parent : {4U, 6U, 8U})
        CHECK(rejects(d, remove(BlockId{parent}, 0)));
    CHECK_FALSE(rejects(d, remove(BlockId{2}, 0)));
    CHECK_FALSE(rejects(d, remove(BlockId{3}, 0)));
    CHECK_FALSE(rejects(d, ReplaceChildren{StoryId{2}, 0, 1, list(withId(30, p())), {}}));
    // Nor may a new one be empty.
    CHECK(rejects(d, insert(bodyId, 0, list(withId(30, Wrapper{})))));
    CHECK(rejects(d, insert(bodyId, 0, list(withId(30, FieldBlock{})))));
    CHECK(rejects(d, insert(BlockId{3}, 0, std::vector{withId(30, Cell{})})));
    CHECK_FALSE(rejects(d, insert(bodyId, 0, list(withId(30, Table{})))));
}

TEST_CASE("new nodes need IDs that nothing else in the document has") {
    const Document d = sample();
    const auto rejected = [&d](const Block& added) {
        // In the place of the wrapper 11(12, 13).
        return rejects(d, ReplaceChildren{bodyId, 2, 1, list(added), {}});
    };
    CHECK(rejected(withId(0, p())));
    for (std::uint64_t id = 1; id <= 19; ++id) { // 18 is in another story, 19 is new
        INFO("ID " << id);
        const bool used = (id < 11 || id > 13) && id < 19;
        CHECK(rejected(withId(id, p())) == used);
        CHECK(rejected(withId(40, wrapper(*withId(id, p())))) == used);
        CHECK(rejected(withId(id, wrapper(*withId(40, p())))) == used);
    }
    CHECK(rejected(withId(40, wrapper(*withId(40, p())))));
    CHECK(rejected(withId(40, wrapper(p()))));
    CHECK(rejects(d, insert(bodyId, 0, list(withId(40, p()), withId(41, p()), withId(40, p())))));

    const auto rowOf = [](std::uint64_t rowId, std::uint64_t cellId, std::uint64_t textId) {
        Row result;
        result.cells = {withId(cellId, cell(*withId(textId, p())))};
        return std::vector{withId(rowId, result)};
    };
    CHECK_FALSE(rejects(d, insert(BlockId{2}, 0, rowOf(40, 41, 42))));
    CHECK(rejects(d, insert(BlockId{2}, 0, rowOf(2, 41, 42)))); // the parent's own
    CHECK(rejects(d, insert(BlockId{2}, 0, rowOf(40, 3, 42))));
    CHECK(rejects(d, insert(BlockId{2}, 0, rowOf(40, 41, 5))));
}

TEST_CASE("new nodes that are missing or do not fit together are rejected, at any depth") {
    const Document d = sample();
    const auto rejected = [&d](const Block& added) {
        return rejects(d, insert(bodyId, 0, list(added))) &&
               rejects(d, insert(bodyId, 0, list(withId(50, wrapper(added)))));
    };
    CHECK(rejected(Ref<Paragraph>()));
    CHECK(rejected(Ref<Table>()));
    CHECK(rejects(d, insert(BlockId{2}, 0, std::vector<Ref<Row>>{nullptr})));
    CHECK(rejects(d, insert(BlockId{3}, 0, std::vector<Ref<Cell>>{nullptr})));
    Table broken;
    broken.rows = {nullptr};
    CHECK(rejected(withId(30, broken)));
    Row brokenRow;
    brokenRow.cells = {nullptr};
    broken.rows = {withId(31, brokenRow)};
    CHECK(rejected(withId(30, broken)));

    // Attributes that SetBlockAttrs would not take. Undoing a step that repairs them would fail.
    const auto without = [&rejected](auto node, auto member) {
        node.*member = nullptr;
        return rejected(withId(30, std::move(node)));
    };
    CHECK(without(p(), &Paragraph::props));
    CHECK(without(Table{}, &Table::props));
    CHECK(without(wrapper(*withId(31, p())), &Wrapper::shell));
    CHECK(without(contents(*withId(31, p())), &FieldBlock::field));
    CHECK(without(opaque(), &OpaqueBlock::xml));
    CHECK_FALSE(rejected(withId(30, opaque())));

    // A later step in the same transaction relies on content that fits together.
    const auto paragraphWith = [](const auto& change) {
        Paragraph result = p({r(u"ab"), obj(Break{})});
        change(result);
        return withId(30, result);
    };
    CHECK_FALSE(rejected(paragraphWith([](Paragraph&) {})));
    CHECK(rejected(paragraphWith([](Paragraph& v) { v.runs.clear(); })));
    CHECK(rejected(paragraphWith([](Paragraph& v) { v.objects.clear(); })));
    CHECK(rejected(paragraphWith([](Paragraph& v) { v.objects = {Ref<Break>()}; })));
    CHECK(rejected(paragraphWith([](Paragraph& v) { v.text[0] = 0xD83D; })));
}

// --- SetPart

TEST_CASE("each part of the document is replaced alone, and undo restores the very pointer") {
    const Document before = sample();
    const auto check = [&before](auto value, auto member) {
        Document d = before;
        const Applied done = apply(d, SetPart{value});
        CHECK(d.*member == value);
        checkIdentity(done, {1}, 3);
        Document expected = before;
        expected.*member = value;
        CHECK(d == expected);
        CHECK(d.stories == before.stories);
        REQUIRE(applyStep(d, done.inverse).ok());
        CHECK(d.*member == before.*member);
        CHECK(rejects(before, SetPart{decltype(value)()}));
    };
    StyleSheet styles;
    styles.styles = {ref(Style{})};
    check(ref(styles), &Document::styles);
    Numbering numbering;
    numbering.abstracts.emplace_back();
    check(ref(numbering), &Document::numbering);
    DocSettings settings;
    settings.evenAndOddHeaders = true;
    check(ref(settings), &Document::settings);
    check(ref(only(&SectionProps::headerDefault, StoryId{2})), &Document::finalSection);

    Document withComment =
        withStory(before, Story{{3}, StoryKind::Comment, BlockList(list(withId(30, p()))), {}});
    Comment comment;
    comment.id = {1};
    comment.story = {3};
    const auto comments = ref(CommentTable({comment}));
    const Document old = withComment;
    const Applied done = apply(withComment, SetPart{comments});
    CHECK(withComment.comments == comments);
    REQUIRE(applyStep(withComment, done.inverse).ok());
    CHECK(withComment.comments == old.comments);
    CHECK(rejects(old, SetPart{Ref<CommentTable>()}));
}

TEST_CASE("a story is added, replaced and removed, and undo restores the very story") {
    Document d = sample();
    const Document before = d;
    const auto added = ref(Story{{5}, StoryKind::Footer, BlockList(list(withId(30, p(u"footer")))), "rId5"});
    const Applied add = apply(d, SetPart{SetStory{added}});
    CHECK(d.stories->find({5}) == added);
    CHECK(d.stories->body() == before.stories->body());
    CHECK(d.stories->find({2}) == before.stories->find({2}));
    checkMap(add, {{18}, 2}, {{18}, 2});
    checkBack(add, {{30}, 2}, {}, true);
    const Applied undoAdd = applyOnly(d, add.inverse);
    CHECK(d == before);
    checkMap(undoAdd, {{30}, 2}, {}, {}, true);

    const auto changed =
        ref(Story{{2},
                  StoryKind::Header,
                  BlockList(list(withId(30, wrapper(*withId(31, p(u"x")))), withId(18, p(u"head")))),
                  {}});
    const Applied replace = apply(d, SetPart{SetStory{changed}});
    CHECK(d.stories->find({2}) == changed);
    CHECK(d.stories->all().size() == 2);
    checkIdentity(replace, {18}, 4);
    checkMap(replace, {{18}, 5}, {{18}, 4}, {{18}, 4}, true);
    checkBack(replace, {{31}, 1}, {{18}, 0}, true);
    REQUIRE(applyStep(d, replace.inverse).ok());
    CHECK(d.stories->find({2}) == before.stories->find({2}));

    const Applied removal = apply(d, SetPart{RemoveStory{{2}}});
    CHECK(d.stories->all().size() == 1);
    checkMap(removal, {{18}, 2}, {}, {}, true);
    checkMap(removal, {{1}, 2}, {{1}, 2});
    REQUIRE(applyStep(d, removal.inverse).ok());
    CHECK(d.stories->find({2}) == before.stories->find({2}));
}

TEST_CASE("the body can be replaced: what is gone falls back to the paragraph that stays") {
    Document d = sample();
    Story changed = *d.stories->body();
    changed.blocks = BlockList(list(withId(30, p(u"new")), Block(body(d).at(5))));
    const Applied done = apply(d, SetPart{SetStory{ref(changed)}});
    checkMap(done, {{5}, 1}, {{17}, 0}, {{17}, 0}, true);
    checkMap(done, {{1}, 3}, {{17}, 0}, {{17}, 0}, true);
    checkIdentity(done, {17}, 4);
    checkBack(done, {{30}, 2}, {{17}, 0}, true);
}

TEST_CASE("a story part is rejected if it is missing, empty, or would leave no body or two") {
    const Document d = sample();
    const auto rejected = [&d](StoryId id, StoryKind kind, std::vector<Block> blocks) {
        return rejects(d, SetPart{SetStory{ref(Story{id, kind, BlockList(blocks), {}})}});
    };
    const auto fresh = list(withId(30, p()));
    CHECK_FALSE(rejected({5}, StoryKind::Header, fresh));
    CHECK_FALSE(rejected({1}, StoryKind::Body, fresh));
    CHECK(rejects(d, SetPart{SetStory{}}));
    CHECK(rejects(d, SetPart{RemoveStory{{1}}}));
    CHECK(rejects(d, SetPart{RemoveStory{{5}}}));
    CHECK(rejects(d, SetPart{RemoveStory{}}));
    CHECK(rejected({0}, StoryKind::Header, fresh));
    CHECK(rejected({5}, StoryKind::Header, {}));
    CHECK(rejected({5}, StoryKind::Body, fresh));
    CHECK(rejected({2}, StoryKind::Body, fresh));
    CHECK(rejected({1}, StoryKind::Header, fresh));
    CHECK(rejected({5}, StoryKind::Header, list(withId(1, p())))); // in the body
    CHECK(rejected({2}, StoryKind::Header, list(withId(1, p()))));
    CHECK_FALSE(rejected({2}, StoryKind::Header, list(withId(18, p()))));
    CHECK(rejected({5}, StoryKind::Header, list(withId(0, p()))));
    CHECK(rejected({5}, StoryKind::Header, list(Ref<Paragraph>())));
}

// --- Both

TEST_CASE("steps leave whole-document rules to validation, so that a transaction can pass through them") {
    Document d = sample();
    const Applied narrow = applyOnly(d, SetBlockAttrs{{2}, TableAttrs{}}); // a grid without columns
    CHECK_FALSE(validate(d).empty());
    REQUIRE(applyStep(d, narrow.inverse).ok());
    const Applied noParagraphAtEnd = applyOnly(d, remove(bodyId, 5));
    CHECK_FALSE(validate(d).empty());
    REQUIRE(applyStep(d, noParagraphAtEnd.inverse).ok());
    applyOnly(d, SetPart{RemoveStory{{2}}});
    CHECK(d.stories->all().size() == 1);
}
