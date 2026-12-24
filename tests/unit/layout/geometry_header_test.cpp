#include "layout/geometry.h"

#include "property/start_document.h"
#include "support/carets.h"
#include "support/headers.h"
#include "support/page_numbers.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <vector>

// Carets, clicks and selections in headers and footers. Pages of 120 by 150 points, with the header at 5.

using namespace de;
using namespace de::test;

namespace {

// Three pages, whose body is the block 1; on the second one the header is another one.
LayoutState threePages() {
    SectionProps props = with(headed(), &SectionProps::headerDefault, StoryId{2});
    props.headerEven = StoryId{3};
    props.footerDefault = StoryId{4};
    return laidOut(withEvenPages(
        inSection(doc(rows(30), story(StoryKind::Header, p(u"odd words"), p(u"two")),
                      story(StoryKind::Header, p(u"even")), story(StoryKind::Footer, p(u"foot"))),
                  props)));
}

BlockId firstOf(const LayoutState& state, std::uint64_t story) {
    const Block block = state.document.stories->find({story})->blocks.at(0);
    return std::get<Ref<Paragraph>>(block)->id;
}

Rect rect(double x, double y, double width, double height) { return {pt(x), pt(y), pt(width), pt(height)}; }

} // namespace

TEST_CASE("which part of a page a point is in") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    const auto at = [&](std::size_t page, double y) { return found(geometry.areaAt(page, {pt(50), pt(y)})); };
    CHECK(at(0, 7) == PageArea{RegionKind::Header, 0, PagePart::Default, StoryId{2}});
    CHECK(at(1, 7) == PageArea{RegionKind::Header, 0, PagePart::Even, StoryId{3}});
    CHECK(at(1, 146) ==
          PageArea{RegionKind::Footer, 0, PagePart::Even, {}}); // there is none, but it can get one
    CHECK(at(2, 146) == PageArea{RegionKind::Footer, 0, PagePart::Default, StoryId{4}});
    CHECK(at(2, 70) == PageArea{RegionKind::Body, 0, PagePart::Default, {}});
    CHECK_FALSE(geometry.areaAt(3, {}));
}

TEST_CASE("a click in a header, and a caret on the page that it is asked for") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    const BlockId odd = firstOf(state, 2), even = firstOf(state, 3);
    const Caret hit = found(geometry.hitTest(2, {pt(26), pt(7)}, RegionKind::Header));
    CHECK(hit.position == Position{odd, 3});
    CHECK(geometry.caretRect(hit, 2) == PageRect{2, rect(25, 5, 0, 10)});
    CHECK(geometry.caretRect(hit, 0) == PageRect{0, rect(25, 5, 0, 10)});
    CHECK(geometry.caretRect(hit) == PageRect{0, rect(25, 5, 0, 10)});
    // The page beside it shows another header, so the closest one counts.
    CHECK(found(geometry.caretRect(hit, 1)).page == 0);
    CHECK(found(geometry.caretRect({{even, 0}, Affinity::After}, 2)).page == 1);
    CHECK(found(geometry.caretRect(hit, 99)).page == 2);
    CHECK(found(geometry.hitTest(1, {pt(12), pt(7)}, RegionKind::Header)).position.block == even);
    CHECK_FALSE(geometry.hitTest(1, {pt(12), pt(146)}, RegionKind::Footer));
    // The body has its places as before.
    CHECK(found(geometry.hitTest(2, {pt(26), pt(7)})).position.block == BlockId{1});
    CHECK(found(geometry.caretRect({{{1}, 0}, Affinity::After}, 2)).page == 0);
}

TEST_CASE("keys stay in a header") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    const BlockId odd = firstOf(state, 2);
    const auto moved = [&](std::uint32_t from, Move move) {
        return geometry.moveCaret({{odd, from}, Affinity::After}, move, pt(10), 2).position;
    };
    CHECK(moved(1, Move::Right) == Position{odd, 2});
    CHECK(moved(0, Move::Left) == Position{odd, 0});
    CHECK(moved(1, Move::WordRight) == Position{odd, 3});
    CHECK(moved(3, Move::Up) == Position{odd, 3});
    const Position below = moved(0, Move::Down);
    CHECK(below.block != odd);
    CHECK(geometry.moveCaret({below, Affinity::After}, Move::Down, pt(10), 2).position == below);
    CHECK(moved(9, Move::Right) == below);
    CHECK(moved(5, Move::DocumentStart) == Position{odd, 0});
    CHECK(moved(5, Move::DocumentEnd) == Position{below.block, 3});
}

TEST_CASE("a selection in a header shows on one page") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    const BlockId odd = firstOf(state, 2);
    const Selection selection{{odd, 0}, {odd, 3}};
    CHECK(geometry.selectionRects(selection, 0, 3, 2) == std::vector{PageRect{2, rect(10, 5, 15, 10)}});
    CHECK(geometry.selectionRects(selection) == std::vector{PageRect{0, rect(10, 5, 15, 10)}});
    CHECK(geometry.selectionRects(selection, 0, 2, 2).empty()); // that page is not asked for
}

TEST_CASE("what is cut off from a header has no caret") {
    SectionProps props = with(headed(), &SectionProps::headerDefault, StoryId{2});
    const LayoutState state = laidOut(inSection(doc(p(u"x"), story(StoryKind::Header, rows(9))), props));
    REQUIRE(state.pages.at(0)->header.isCut); // after 75 points, in the eighth line
    const Geometry geometry(state);
    const BlockId block = firstOf(state, 2);
    CHECK(geometry.caretRect({{block, 14}, Affinity::After}) == PageRect{0, rect(10, 75, 0, 5)});
    CHECK_FALSE(geometry.caretRect({{block, 16}, Affinity::After}));
    CHECK(geometry.selectionRects({{block, 14}, {block, 17}}) ==
          std::vector{PageRect{0, rect(10, 75, 7.5, 5)}});
    CHECK(found(geometry.hitTest(0, {pt(12), pt(100)}, RegionKind::Header)).position == Position{block, 14});
}

TEST_CASE("no key goes to what is cut off from a header") {
    SectionProps props = with(headed(), &SectionProps::headerDefault, StoryId{2});
    const LayoutState state =
        laidOut(inSection(doc(p(u"x"), story(StoryKind::Header, rows(12), p(u"cut"), p(u"off"))), props));
    REQUIRE(state.pages.at(0)->header.isCut); // in the eighth line, which begins at 14
    const Geometry geometry(state);
    const BlockId block = firstOf(state, 2);
    const auto moved = [&](std::uint32_t from, Move move) {
        return geometry.moveCaret({{block, from}, Affinity::After}, move, pt(10)).position;
    };
    CHECK(moved(12, Move::Down) == Position{block, 14});
    CHECK(moved(14, Move::Down) == Position{block, 14});
    CHECK(moved(14, Move::Right) == Position{block, 15});
    for (const Move move : {Move::Right, Move::WordRight, Move::Down, Move::LineEnd})
        CHECK(moved(15, move) == Position{block, 15});
    CHECK(moved(0, Move::DocumentEnd) == Position{block, 15});
    // From a place that was cut off since, it goes back to what shows.
    CHECK(moved(20, Move::Down) == Position{block, 15});
    CHECK(moved(20, Move::Left) == Position{block, 14});
}

TEST_CASE("keys pass the cut-off text of a cell") {
    SectionProps props = with(headed(), &SectionProps::headerDefault, StoryId{2});
    const LayoutState state = laidOut(
        inSection(doc(p(u"x"), story(StoryKind::Header,
                                     fixedTable({40, 40}, row(cell(rows(12)), cell(p(u"b")))), p(u"end"))),
                  props));
    REQUIRE(state.pages.at(0)->header.isCut);
    const Geometry geometry(state);
    const BlockId a = found(geometry.hitTest(0, {pt(12), pt(8)}, RegionKind::Header)).position.block;
    const BlockId b = found(geometry.hitTest(0, {pt(52), pt(8)}, RegionKind::Header)).position.block;
    CHECK(geometry.moveCaret({{a, 15}, Affinity::After}, Move::Right).position == Position{b, 0});
    CHECK(geometry.moveCaret({{b, 1}, Affinity::After}, Move::Right).position == Position{b, 1});
}

TEST_CASE("tables in a header have carets, clicks and selected cells") {
    SectionProps props = with(headed(), &SectionProps::headerDefault, StoryId{2});
    const LayoutState state = laidOut(inSection(
        doc(fixedTable({50, 50}, row(cell(p(u"a")), cell(p(u"b")))), rows(20),
            story(StoryKind::Header, fixedTable({40, 40}, row(cell(p(u"ccc")), cell(p(u"ddd")))), p(u"e"))),
        props));
    const Geometry geometry(state);
    const Caret c = found(geometry.hitTest(1, {pt(12), pt(8)}, RegionKind::Header));
    const Caret d = found(geometry.hitTest(1, {pt(52), pt(8)}, RegionKind::Header));
    CHECK(c.position.block != d.position.block);
    CHECK(found(geometry.caretRect(d, 1)) == PageRect{1, rect(50, 5, 0, 10)});
    CHECK(geometry.selectionRects({c.position, d.position}, 0, 9, 1) ==
          std::vector{PageRect{1, rect(10, 5, 40, 10)}, PageRect{1, rect(50, 5, 40, 10)}});
}

TEST_CASE("clicks and keys in random headers") {
    std::size_t hits = 0, cut = 0;
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const Document document =
            withRandomHeaders(withLayout(property::startDocument(seed), random), random);
        const LayoutState state = settled(document).state;
        const Geometry geometry(state);
        for (int i = 0; i < 60; ++i) {
            const std::size_t page = random() % state.pages.size();
            const RegionKind kind = random() % 2 == 0 ? RegionKind::Header : RegionKind::Footer;
            const Region& region =
                kind == RegionKind::Header ? state.pages[page]->header : state.pages[page]->footer;
            const Point point{pt(static_cast<double>(random() % 120)),
                              pt(static_cast<double>(random() % 80))};
            const std::optional<Caret> hit = geometry.hitTest(page, point, kind);
            REQUIRE(hit.has_value() == (region.story != StoryId{}));
            if (!hit)
                continue;
            ++hits;
            const Leaves leaves(*document.stories->find(region.story), document.finalSection);
            const auto isIn = [&leaves](const Caret& caret) {
                return std::ranges::find(leaves.all, caret.position.block, &Leaf::id) != leaves.all.end();
            };
            REQUIRE(isIn(*hit));
            if (region.rect.height > 0 && !region.isCut) {
                const PageRect place = found(geometry.caretRect(*hit, page));
                REQUIRE(place.page == page);
                REQUIRE(place.rect.y >= region.rect.y);
                REQUIRE(place.rect.y + place.rect.height <= region.rect.y + region.rect.height);
            }
            Caret at = *hit;
            for (int key = 0; key < 8; ++key) {
                at = geometry.moveCaret(at, static_cast<Move>(random() % 10), pt(20), page);
                REQUIRE(isIn(at));
                if (region.isCut && geometry.caretRect(*hit, page)) {
                    ++cut;
                    REQUIRE(geometry.caretRect(at, page));
                }
            }
        }
    }
    CHECK(hits > 500);
    CHECK(cut > 100);
}
