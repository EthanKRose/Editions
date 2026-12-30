#include "layout/geometry.h"

#include "core/commands/tables.h"
#include "property/start_document.h"
#include "support/carets.h"
#include "support/fake_shaper.h"
#include "support/headers.h"
#include "support/random_tables.h"
#include "support/tables.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Carets, clicks and selections in tables. The body of a page is 100 by 50 points; a letter is 5 wide and a
// line 10 high.

using namespace de;
using namespace de::test;

namespace {

// A document whose paragraphs are named by their first letter.
class Named {
public:
    template <class... Parts> explicit Named(Parts... parts) : state(laidOut(pages(std::move(parts)...))) {}
    const LayoutState state;

    Position at(char16_t name, std::uint32_t offset = 0) const {
        const auto leaf = std::ranges::find_if(state.leaves->all, [name](const Leaf& each) {
            return each.paragraph && (*each.paragraph)->text.starts_with(name);
        });
        REQUIRE(leaf != state.leaves->all.end());
        return {leaf->id(), offset};
    }
    // "b2" is behind the second letter of b.
    std::string name(const std::optional<Position>& place) const {
        if (!place)
            return "none";
        for (const Leaf& leaf : state.leaves->all)
            if (leaf.id() == place->block) {
                const std::u16string& text = (*leaf.paragraph)->text;
                return (text.empty() ? "." : std::string(1, static_cast<char>(text[0]))) +
                       std::to_string(place->offset);
            }
        return "?";
    }
    std::string click(double x, double y, std::size_t page = 0) const {
        const std::optional<Caret> hit = Geometry(state).hitTest(page, {pt(x + 10), pt(y + 10)});
        return name(hit ? std::optional(hit->position) : std::nullopt);
    }
    // The places that a key leads to, one after another, up to the last one.
    std::string keys(Position from, Move move, double wantedX = 0) const {
        std::string result;
        Caret caret{from};
        for (int i = 0; i < 40; ++i) {
            const Caret next = Geometry(state).moveCaret(caret, move, pt(wantedX + 10));
            if (next == caret)
                break;
            caret = next;
            result += (result.empty() ? "" : " ") + name(caret.position);
        }
        return result;
    }
    // "0: 0,0 20x10" with the page in front.
    std::vector<std::string> selected(Position anchor, Position head) const {
        std::vector<std::string> result;
        for (const PageRect& each : Geometry(state).selectionRects({anchor, head})) {
            std::ostringstream out;
            out << each.page << ": " << shown::left(each.rect.x) << ',' << shown::left(each.rect.y) << ' '
                << toPoints(each.rect.width) << 'x' << toPoints(each.rect.height);
            result.push_back(out.str());
        }
        return result;
    }
    std::string cellBeside(Position from, bool isNext) const {
        const std::optional<Selection> cell = Geometry(state).cellBeside(from, isNext);
        return cell ? name(cell->anchor) + "-" + name(cell->head) : "none";
    }
};
using Rects = std::vector<std::string>;

Cell text(const std::u16string& content) { return cell(p(content)); }
CellProps merged(VerticalMerge merge) { return only(&CellProps::verticalMerge, merge); }

// x / a | b / c1 c2 | d / z, in columns of 40 and 60.
Named plain() {
    return Named(p(u"x"), fixedTable({40, 60}, row(text(u"a"), text(u"bb")), row(text(u"c\ncc"), text(u"d"))),
                 p(u"z"));
}

} // namespace

TEST_CASE("a click in a table finds the closest place in its cell") {
    const Named state = plain();
    CHECK(state.click(1, 15) == "a0");
    CHECK(state.click(38, 15) == "a1"); // not the closer b
    CHECK(state.click(41, 15) == "b0");
    CHECK(state.click(90, 15) == "b2");
    CHECK(state.click(41, 35) == "d0"); // below its line, beside the second one of c
    CHECK(state.click(1, 35) == "c2");
    CHECK(state.click(1, 25) == "c0");
    CHECK(state.click(-8, 25) == "c0"); // beside the table
    CHECK(state.click(500, 25) == "d1");
    CHECK(state.click(60, 45) == "z1");
    CHECK(state.click(60, 5) == "x1");
}

TEST_CASE("clicks where a cell shows nothing, and in tables in cells") {
    const Table inner = fixedTable({20, 20}, row(text(u"i"), text(u"j")));
    const Named nested(fixedTable({40, 40}, row(cell(p(u"a"), inner, p(u"b")), text(u"c"))), p(u"z"));
    CHECK(nested.click(2, 15) == "i0");
    CHECK(nested.click(22, 15) == "j0");
    CHECK(nested.click(2, 25) == "b0");
    CHECK(nested.click(42, 25) == "c0");
    // A merged cell over the end of a page: it goes on there without text.
    const Named cut(
        fixedTable({40, 40}, row(with(merged(VerticalMerge::Start), text(u"a")), text(u"b\nb\nb")),
                   row(with(merged(VerticalMerge::Continue), text(u"hidden")), text(u"c\nc\nc\nc"))),
        p(u"z"));
    REQUIRE(cut.state.pages.size() == 2);
    CHECK(cut.click(2, 35) == "a0");
    CHECK(cut.click(2, 5, 1) == "c4");
}

TEST_CASE("a click on a repeated header goes to the text below it") {
    const Named state(
        fixedTable({40}, with(headerRow(), row(text(u"h"))), row(text(u"a\na\na\na")), row(text(u"b\nb"))),
        p(u"z"));
    REQUIRE(state.state.pages.size() == 2);
    CHECK(state.click(1, 1, 1) == "b0");
    CHECK(state.keys(state.at(u'a', 6), Move::Down) == "b0 b2 z0");
    CHECK(state.keys(state.at(u'b'), Move::Up) == "a6 a4 a2 a0 h0");
}

TEST_CASE("left and right go from cell to cell in reading order") {
    const Named state = plain();
    CHECK(state.keys(state.at(u'x'), Move::Right) == "x1 a0 a1 b0 b1 b2 c0 c1 c2 c3 c4 d0 d1 z0 z1");
    CHECK(state.keys(state.at(u'z'), Move::Left) == "d1 d0 c4 c3 c2 c1 c0 b2 b1 b0 a1 a0 x1 x0");
    CHECK(state.keys(state.at(u'a'), Move::WordRight) == "a1 b0 b2 c0 c1 c2 c4 d0 d1 z0 z1");
}

TEST_CASE("up and down stay in the column") {
    const Named state = plain();
    CHECK(state.keys(state.at(u'x'), Move::Down, 2) == "a0 c0 c2 z0");
    CHECK(state.keys(state.at(u'x'), Move::Down, 47) == "b1 d1 z1");
    CHECK(state.keys(state.at(u'z'), Move::Up, 47) == "d1 b1 x1");
    CHECK(state.keys(state.at(u'z'), Move::Up, 2) == "c2 c0 a0 x0");
    // Into the nested table and out of it.
    const Table inner = fixedTable({20, 20}, row(text(u"i"), text(u"j")), row(text(u"k"), text(u"l")));
    const Named nested(fixedTable({40, 40}, row(cell(p(u"a"), inner, p(u"b")), text(u"c"))), p(u"z"));
    CHECK(nested.keys(nested.at(u'a'), Move::Down, 21) == "j0 l0 b1 z1");
    CHECK(nested.keys(nested.at(u'z'), Move::Up, 1) == "b0 k0 i0 a0");
    CHECK(nested.keys(nested.at(u'z'), Move::Up, 41) == "c0");
}

TEST_CASE("up and down where the margins of a cell are higher than the page") {
    const Named state(p(u"x"),
                      fixedTable({40}, row(with(only(&CellProps::marginTop, pt(700)), text(u"a"))),
                                 row(with(only(&CellProps::marginBottom, pt(700)), text(u"b")))),
                      p(u"z"));
    CHECK(state.keys(state.at(u'x'), Move::Down, 1) == "a0 b0 z0");
    CHECK(state.keys(state.at(u'z'), Move::Up, 1) == "b0 a0 x0");
    // They leave no room for the row of the table in the cell, but for its text.
    const Table inner = fixedTable({20}, row(text(u"i")));
    const Named nested(
        p(u"x"), fixedTable({40}, row(with(only(&CellProps::marginTop, pt(700)), cell(inner, p(u"b"))))),
        p(u"z"));
    CHECK(shown::cells(*nested.state.pages.at(1)) == "0,0 40x50  0,40 20x10");
    CHECK(nested.keys(nested.at(u'x'), Move::Down, 1) == "i0 b0 z0");
    CHECK(nested.keys(nested.at(u'z'), Move::Up, 1) == "b0 i0 x0");
}

TEST_CASE("up and down over merged cells") {
    const Named state(fixedTable({40, 40}, row(with(merged(VerticalMerge::Start), text(u"a")), text(u"b")),
                                 row(with(merged(VerticalMerge::Continue), cell(p())), text(u"c")),
                                 row(text(u"d"), text(u"e"))),
                      p(u"z"));
    CHECK(state.keys(state.at(u'a'), Move::Down, 1) == "d0 z0");
    CHECK(state.keys(state.at(u'b'), Move::Down, 41) == "c0 e0 z1");
    CHECK(state.keys(state.at(u'z'), Move::Up, 1) == "d0 a0");
    CHECK(state.keys(state.at(u'z'), Move::Up, 41) == "e0 c0 b0");
}

TEST_CASE("a row that goes on on the next page: keys and carets") {
    // Page 1: a a a a a | b b, page 2: a a |; then c | d.
    const Named state(
        fixedTable({40, 40}, row(text(u"a\na\na\na\na\na\na"), text(u"b\nb")), row(text(u"c"), text(u"d"))),
        p(u"z"));
    REQUIRE(state.state.pages.size() == 2);
    CHECK(found(Geometry(state.state).caretRect({state.at(u'a', 12)})).page == 1);
    CHECK(found(Geometry(state.state).caretRect({state.at(u'b')})).page == 0);
    CHECK(state.keys(state.at(u'a'), Move::Down, 0) == "a2 a4 a6 a8 a10 a12 c0 z0");
    CHECK(state.keys(state.at(u'b'), Move::Down, 41) == "b2 d0 z1"); // its cell goes on, empty
    CHECK(state.keys(state.at(u'd'), Move::Up, 41) == "b2 b0");
    CHECK(state.keys(state.at(u'c'), Move::Up, 0) == "a12 a10 a8 a6 a4 a2 a0");
    CHECK(state.keys(state.at(u'a', 8), Move::Right) == "a9 a10 a11 a12 a13 b0 b1 b2 b3 c0 c1 d0 d1 z0 z1");
    CHECK(state.keys(state.at(u'b', 1), Move::Left) == "b0 a13 a12 a11 a10 a9 a8 a7 a6 a5 a4 a3 a2 a1 a0");
}

TEST_CASE("a selection within a cell, and over the edge of a table, is one of text") {
    const Named state = plain();
    CHECK(state.selected(state.at(u'b'), state.at(u'b', 1)) == Rects{"0: 40,10 5x10"});
    CHECK(state.selected(state.at(u'c', 3), state.at(u'c')) == Rects{"0: 0,20 7.5x10", "0: 0,30 5x10"});
    CHECK(state.selected(state.at(u'x'), state.at(u'a', 1)) == Rects{"0: 0,0 7.5x10", "0: 0,10 5x10"});
}

TEST_CASE("a selection over cells is that of whole cells") {
    const Named state = plain();
    const Rects column{"0: 0,10 40x10", "0: 0,20 40x20"};
    CHECK(state.selected(state.at(u'a', 1), state.at(u'c')) == column);
    CHECK(state.selected(state.at(u'c', 1), state.at(u'a')) == column);
    CHECK(state.selected(state.at(u'a'), state.at(u'b')) == Rects{"0: 0,10 40x10", "0: 40,10 60x10"});
    CHECK(state.selected(state.at(u'b'), state.at(u'c')) ==
          Rects{"0: 0,10 40x10", "0: 40,10 60x10", "0: 0,20 40x20", "0: 40,20 60x20"});

    // The table around the one that an end is in.
    const Table inner = fixedTable({20, 20}, row(text(u"i"), text(u"j")));
    const Named nested(fixedTable({40, 40}, row(cell(p(u"a"), inner, p(u"b")), text(u"c"))), p(u"z"));
    CHECK(nested.selected(nested.at(u'i'), nested.at(u'j')) == Rects{"0: 0,10 20x10", "0: 20,10 20x10"});
    CHECK(nested.selected(nested.at(u'i'), nested.at(u'c')) == Rects{"0: 0,0 40x30", "0: 40,0 40x30"});
    CHECK(nested.selected(nested.at(u'a'), nested.at(u'i')) == Rects{"0: 0,0 7.5x10"});
}

TEST_CASE("cells selected over pages, without repeated headers") {
    const Named state(fixedTable({40, 30}, with(headerRow(), row(text(u"h"), text(u"i"))),
                                 row(text(u"a\na\na"), text(u"b")), row(text(u"c\nc"), text(u"d"))),
                      p(u"z"));
    REQUIRE(state.state.pages.size() == 2);
    const Rects all{"0: 0,0 40x10", "0: 0,10 40x30", "0: 0,40 40x10", "1: 0,10 40x10"};
    CHECK(state.selected(state.at(u'h'), state.at(u'c')) == all);
    const std::vector<PageRect> second =
        Geometry(state.state).selectionRects({state.at(u'h'), state.at(u'c')}, 1);
    REQUIRE(second.size() == 1);
    CHECK(second[0].page == 1);
}

TEST_CASE("a merged cell is selected as a whole, also where the page ends in it") {
    const auto start = [](Cell cell) { return with(merged(VerticalMerge::Start), std::move(cell)); };
    const auto rest = [] { return with(merged(VerticalMerge::Continue), cell(p())); };
    // The merged cell has a box on each page.
    const Named state(fixedTable({40, 30}, row(start(text(u"a")), text(u"b\nb\nb")),
                                 row(rest(), text(u"c\nc")), row(rest(), text(u"d"))),
                      p(u"z"));
    REQUIRE(state.state.pages.size() == 2);
    // The two cells beside it reach into it, so it is selected, and all of it shows that.
    CHECK(state.selected(state.at(u'c'), state.at(u'd')) == Rects{"0: 40,30 30x20", "1: 40,0 30x10"});
    CHECK(state.selected(state.at(u'a'), state.at(u'd')) ==
          Rects{"0: 0,0 40x50", "0: 40,0 30x30", "0: 40,30 30x20", "1: 0,0 40x10", "1: 40,0 30x10"});
    // A wide cell in between reaches into the first column.
    const Named wide(fixedTable({40, 30}, row(start(text(u"a")), text(u"b\nb\nb")),
                                row(rest(), text(u"c\nc")), row(rest(), text(u"d")),
                                row(text(u"e"), text(u"f"))),
                     p(u"z"));
    CHECK(wide.selected(wide.at(u'c'), wide.at(u'e')) == Rects{"0: 0,0 40x50", "0: 40,30 30x20",
                                                               "1: 0,0 40x10", "1: 40,0 30x10",
                                                               "1: 0,10 40x10", "1: 40,10 30x10"});
}

TEST_CASE("keys, carets and selections in a merged cell whose text goes over pages") {
    const auto start = [](Cell cell) { return with(merged(VerticalMerge::Start), std::move(cell)); };
    const auto rest = [] { return with(merged(VerticalMerge::Continue), cell(p())); };
    // Page 1: a a a a | b b, c c; page 2: a a | c, d.
    const Named state(p(u"x"),
                      fixedTable({40, 40}, row(start(text(u"a\na\na\na\na\na")), text(u"b\nb")),
                                 row(rest(), text(u"c\nc\nc")), row(rest(), text(u"d"))),
                      p(u"z"));
    REQUIRE(state.state.pages.size() == 2);
    const Geometry geometry(state.state);
    CHECK(found(geometry.caretRect({state.at(u'a', 6)})).page == 0);
    CHECK(found(geometry.caretRect({state.at(u'a', 8)})).page == 1);
    CHECK(found(geometry.caretRect({state.at(u'c', 4)})).page == 1);
    CHECK(state.click(2, 5, 1) == "a8");
    CHECK(state.click(42, 5, 1) == "c4");
    CHECK(state.keys(state.at(u'a'), Move::Down, 0) == "a2 a4 a6 a8 a10 z0");
    CHECK(state.keys(state.at(u'z'), Move::Up, 0) == "a10 a8 a6 a4 a2 a0 x0");
    CHECK(state.keys(state.at(u'b'), Move::Down, 41) == "b2 c0 c2 c4 d0 z1");
    CHECK(state.keys(state.at(u'a', 9), Move::Right).starts_with("a10 a11 b0 b1 "));
    CHECK(state.keys(state.at(u'b', 1), Move::Left).starts_with("b0 a11 a10 a9 a8 a7 "));
    // Text within the cell, on both pages, and from before the table to behind it.
    const auto pagesOf = [&](Selection selection) {
        std::string pages;
        for (const PageRect& rect : geometry.selectionRects(selection))
            pages += std::to_string(rect.page);
        return pages;
    };
    CHECK(pagesOf({state.at(u'a', 6), state.at(u'a', 9)}) == "01");
    CHECK(pagesOf({state.at(u'x'), state.at(u'b', 1)}) == "00000011");
}

TEST_CASE("carets in and beside a merged cell while its later pages are missing") {
    const auto start = [](Cell cell) { return with(merged(VerticalMerge::Start), std::move(cell)); };
    const auto rest = [] { return with(merged(VerticalMerge::Continue), cell(p())); };
    // Page 1: a a a | b, c, d, e, f; the text e of the merged cell begins on page 2.
    Table table = fixedTable({40, 40}, row(start(cell(rows(5), p(u"e"))), text(u"bb")));
    for (int i = 0; i < 11; ++i)
        table.rows.push_back(ref(row(rest(), text(u"cc"))));
    table.rows.push_back(ref(row(start(text(u"gg")), text(u"h"))));
    for (int i = 0; i < 9; ++i)
        table.rows.push_back(ref(row(rest(), text(u"i"))));
    const Named state(p(u"z"), table);
    FakeShaper shaper;
    FlowCache cache(shaper);
    LayoutJob job({}, state.state.document, state.state.derived, cache);
    const auto place = [&](char16_t name, std::uint32_t offset) {
        return Geometry(job.state()).caretRect({state.at(name, offset), Affinity::Before});
    };
    while (job.state().pages.empty())
        job.step();
    CHECK(place(u'b', 1));
    CHECK(place(u'b', 2));       // the cell ends in its row
    CHECK_FALSE(place(u'e', 0)); // not at the end of the text that is there
    while (!place(u'e', 0))
        REQUIRE(job.step());
    CHECK_FALSE(job.state().isComplete());
    while (!place(u'g', 0))
        REQUIRE(job.step());
    CHECK_FALSE(job.state().isComplete());
    CHECK(place(u'g', 2)); // the end of the text, although the cell goes on
}

TEST_CASE("the next and the previous cell") {
    const Table inner = fixedTable({20, 20}, row(text(u"i"), text(u"j")));
    const Named state(p(u"x"),
                      fixedTable({40, 40}, row(with(merged(VerticalMerge::Start), text(u"aa")), text(u"b")),
                                 row(with(merged(VerticalMerge::Continue), cell(p())), cell(inner, p(u"c"))),
                                 row(cell(p(u"d"), p(u"ee")), cell(p()))),
                      p(u"z"));
    CHECK(state.cellBeside(state.at(u'a', 1), true) == "b0-b1");
    CHECK(state.cellBeside(state.at(u'b'), false) == "a0-a2");
    CHECK(state.cellBeside(state.at(u'b'), true) == "i0-c1"); // not the hidden one
    CHECK(state.cellBeside(state.at(u'c'), true) == "d0-e2");
    CHECK(state.cellBeside(state.at(u'e'), true) == ".0-.0");
    CHECK(state.cellBeside(state.at(u'd'), false) == "i0-c1");
    CHECK(state.cellBeside(state.at(u'i'), true) == "j0-j1"); // of the innermost table
    CHECK(state.cellBeside(state.at(u'j'), true) == "none");
    CHECK(state.cellBeside(state.at(u'a'), false) == "none");
    CHECK(state.cellBeside(state.at(u'x'), true) == "none");
}

TEMPLATE_TEST_CASE_SIG("clicks, keys and selections in random tables", "", ((std::uint32_t part), part), 0, 1,
                       2) {
    for (std::uint32_t seed = part * 20 + 1; seed <= (part + 1) * 20; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const LayoutState state = laidOut(withTableLooks(withLayout(property::startDocument(seed), random),
                                                         random, seed % 5, seed % 2 == 0));
        const Geometry geometry(state);
        const std::vector<Position> all = caretsOf(state);
        const auto indexOf = [&all](const Caret& caret) {
            const auto found = std::ranges::find(all, caret.position);
            REQUIRE(found != all.end());
            return static_cast<std::size_t>(found - all.begin());
        };
        const auto at = [&](std::size_t i) { return Caret{all[i], Affinity::After}; };
        for (const Position& position : all)
            REQUIRE(geometry.caretRect({position, Affinity::Before}));
        // By words in one direction, no paragraph is left out.
        std::vector<BlockId> visited;
        for (Caret caret = at(0);;) {
            if (visited.empty() || visited.back() != caret.position.block)
                visited.push_back(caret.position.block);
            Caret next = geometry.moveCaret(caret, Move::WordRight);
            if (indexOf(next) <= indexOf(caret))
                next = geometry.moveCaret(caret, Move::WordLeft); // from right to left
            if (indexOf(next) <= indexOf(caret))
                break;
            caret = next;
        }
        std::vector<BlockId> shown;
        for (const Position& position : all)
            if (shown.empty() || shown.back() != position.block)
                shown.push_back(position.block);
        CHECK(visited == shown);

        for (int i = 0; i < 200; ++i) {
            const std::size_t page = random() % state.pages.size();
            const auto somewhere = [&random](Emu size) {
                return static_cast<Emu>(random() % 1000) * size / 800 - size / 10;
            };
            const Caret hit = found(geometry.hitTest(
                page, {somewhere(state.pages[page]->width), somewhere(state.pages[page]->height)}));
            indexOf(hit);
            indexOf(geometry.moveCaret(hit, static_cast<Move>(random() % 10), pt(20)));
            const std::vector<PageRect> rects =
                geometry.selectionRects({hit.position, all[random() % all.size()]});
            for (std::size_t j = 1; j < rects.size(); ++j)
                REQUIRE(rects[j - 1].page <= rects[j].page);
        }
        for (const bool isDown : {true, false})
            for (const double x : {2., 30., 80.}) {
                std::size_t steps = 0;
                PageRect before = found(geometry.caretRect(at(isDown ? 0 : all.size() - 1)));
                for (Caret caret = at(isDown ? 0 : all.size() - 1); steps < 10'000; ++steps) {
                    const Caret next = geometry.moveCaret(caret, isDown ? Move::Down : Move::Up, pt(x + 10));
                    if (next == caret)
                        break;
                    caret = next;
                    const PageRect now = found(geometry.caretRect(caret));
                    const Emu last = before.rect.y + before.rect.height, end = now.rect.y + now.rect.height;
                    // Text that is cut off at the height of its row is below the next one.
                    const bool isCut =
                        std::ranges::count(state.pages[now.page]->cells, true, &CellBox::isClipped) > 0;
                    if (now.page == before.page)
                        REQUIRE((isCut || (isDown ? end > before.rect.y : now.rect.y < last)));
                    else
                        REQUIRE((isDown ? now.page > before.page : now.page < before.page));
                    before = now;
                }
                CHECK(steps < 10'000);
            }
    }
}

// What shows as selected is what a command changes, which takes the cells from selectedCells().
TEST_CASE("the cells that show as selected are those of the commands") {
    std::size_t inCells = 0, asText = 0, nested = 0, overPages = 0, overEdge = 0;
    for (std::uint32_t seed = 1; seed <= 150; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        Document document = withTableLooks(withLayout(property::startDocument(seed), random), random,
                                           seed % 3, seed % 4 != 0);
        for (int i = 0; i < 8; ++i)
            document = withChangedTable(document, random);
        const LayoutState state = laidOut(document);
        const std::vector<Leaf>& leaves = state.leaves->all;
        for (int i = 0; i < 40; ++i) {
            // Ends that are close to one another are often in one table.
            const std::size_t first = random() % leaves.size();
            const std::size_t last = random() % 2 == 0 ? random() % leaves.size()
                                                       : std::min(first + random() % 12, leaves.size() - 1);
            if (first == last || !leaves[first].paragraph || !leaves[last].paragraph)
                continue;
            INFO("from " << leaves[first].id().value << " to " << leaves[last].id().value);
            Selection selection{{leaves[first].id(), 0}, {leaves[last].id(), 0}};
            if (random() % 2 == 0)
                std::swap(selection.anchor, selection.head);
            const std::vector<PageRect> rects = Geometry(state).selectionRects(selection);
            const std::optional<SelectedCells> cells = selectedCells(document, selection);
            const auto isShown = [&](std::size_t page, const Rect& rect) {
                return std::ranges::find(rects, PageRect{page, rect}) != rects.end();
            };
            Paragraphs selected;
            if (cells)
                for (const Ref<Cell>& cell : cells->cells)
                    selected.merge(paragraphsOf(withBody(document, cell->children)));
            for (std::size_t page = 0; page < state.pages.size(); ++page)
                for (const PlacedFragment& item : state.pages[page]->items) {
                    const auto leaf = std::ranges::find(leaves, item.fragment->block, &Leaf::id);
                    if (item.isRepeated || item.region != RegionKind::Body || !leaf->paragraph)
                        continue;
                    const std::vector<PlacedLine>& lines = item.fragment->lines;
                    if (!cells) { // the text from one end to the other; an end of a line may have no room
                        const auto index = static_cast<std::size_t>(leaf - leaves.begin());
                        const Emu top = item.origin.y + lines.front().y, end = item.origin.y + lines.back().y;
                        if (index > std::min(first, last) && index < std::max(first, last) &&
                            lines.back().line->end > lines.front().line->begin)
                            REQUIRE(std::ranges::any_of(rects, [&](const PageRect& each) {
                                return each.page == page && each.rect.y >= top && each.rect.y <= end;
                            }));
                        continue;
                    }
                    // Cells of one table do not lie over one another, unless nothing of them shows.
                    const std::vector<CellBox>& boxes = state.pages[page]->cells;
                    std::uint32_t box = item.cell;
                    while (box != noCell && boxes[box].table != cells->area.table->id)
                        box = boxes[box].around;
                    const bool isInside = box != noCell && isShown(page, boxes[box].rect);
                    if (isInside != selected.contains(leaf->id()))
                        REQUIRE((isInside && (boxes[box].rect.width == 0 || boxes[box].rect.height == 0)));
                }
            inCells += cells ? 1U : 0U;
            asText += cells ? 0U : 1U;
            const LeafRow *firstRow = state.leaves->rowOf(first), *lastRow = state.leaves->rowOf(last);
            nested += cells && *state.leaves->tables[firstRow->table].table != cells->area.table ? 1U : 0U;
            overEdge += !firstRow != !lastRow ? 1U : 0U;
            overPages += cells && !rects.empty() && rects.front().page != rects.back().page ? 1U : 0U;
        }
    }
    CHECK(inCells > 500);
    CHECK(asText > 500);
    CHECK(overPages > 100);
    CHECK(nested > 100);
    CHECK(overEdge > 100);
}

TEST_CASE("clicks and keys in the body pass by the header and footer") {
    SectionProps props = with(headed(), &SectionProps::headerDefault, StoryId{2});
    props.footerDefault = StoryId{3};
    props.marginHeader = props.marginFooter = 0;
    const auto beside = [] { return fixedTable({50, 50}, row(cell(p(u"h")), cell(p(u"i")))); };
    const LayoutState state =
        laidOut(inSection(doc(p(u"a"), rows(20), p(u"z"), story(StoryKind::Header, beside(), p()),
                              story(StoryKind::Footer, beside(), p())),
                          props));
    REQUIRE(state.pages.size() == 2);
    const Geometry geometry(state);
    const auto block = [&](std::size_t page, double y) {
        return found(geometry.hitTest(page, {pt(12), pt(y)})).position.block;
    };
    const BlockId first = state.leaves->all.front().id(), last = state.leaves->all.back().id();
    CHECK(block(0, 6) == first);
    CHECK(block(1, 149) == last);
    const Caret start = found(geometry.hitTest(0, {pt(12), pt(6)}));
    CHECK(geometry.moveCaret(start, Move::Up, pt(12)) == start);
    Caret at = start;
    for (int i = 0; i < 21; ++i)
        at = geometry.moveCaret(at, Move::Down, pt(12));
    CHECK(at.position.block == last);
    CHECK(geometry.selectionRects({{first, 0}, {last, 1}}).size() == 22);
}
