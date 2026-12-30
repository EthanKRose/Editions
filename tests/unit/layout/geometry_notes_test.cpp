#include "layout/geometry.h"

#include "layout/page_builder.h"
#include "support/carets.h"
#include "support/notes.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Clicks, keys and selections in footnotes. The body of a page is 100 by 50 points at 10, 10.

using namespace de;
using namespace de::test;

namespace {

using enum Affinity;

// "a1 a2 | b1" on two pages: the first note has one line on page 1, the second goes over pages 2 and 3.
LayoutState threePages() {
    return laidOut(
        withNotes(pages(p({r(u"a1"), noteRef(1), r(u"\na2\na3")}), p({r(u"b1"), noteRef(2)})), {1, 5}));
}

} // namespace

TEST_CASE("a place on a page is in a note if that is closest") {
    const LayoutState state = threePages();
    REQUIRE(notesIn(state) == Texts{"a1 a2 a3 ~ 1:A1", "b1 ~ 2:B1 B2 B3..", " ~ ..B4 B5"});
    const Geometry geometry(state);
    const auto at = [&](std::size_t page, double y) { return found(geometry.areaAt(page, {pt(30), pt(y)})); };
    CHECK(at(0, 15).kind == RegionKind::Body);
    CHECK(at(0, 42).kind == RegionKind::Body);
    CHECK(at(0, 55).kind == RegionKind::Note);
    CHECK(at(0, 55).story == StoryId{100});
    CHECK(at(0, 49).story == StoryId{100});
    CHECK(at(1, 45).story == StoryId{200});
    CHECK(at(2, 55).story == StoryId{200});
}

TEST_CASE("a click in a note goes there, and one for the body never does") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    const auto in = [&](std::size_t page, double x, double y, StoryId note = {}) {
        return found(geometry.hitTest(page, {pt(x), pt(y)}, RegionKind::Note, note)).position;
    };
    CHECK(in(0, 10, 55) == Position{{100}, 0});
    CHECK(in(0, 100, 55) == Position{{100}, 2});
    CHECK(in(1, 100, 45) == Position{{200}, 5}); // "B1\nB2"
    CHECK(in(2, 100, 59) == Position{{200}, 14});
    CHECK(in(2, 100, 0) == Position{{200}, 11});               // its closest line there
    CHECK(in(1, 100, 59, StoryId{100}) == Position{{100}, 2}); // that note is on another page only
    CHECK(found(geometry.hitTest(0, {pt(10), pt(55)})).position.block == BlockId{1});
    CHECK_FALSE(geometry.hitTest(0, {pt(10), pt(55)}, RegionKind::Note, StoryId{300}));
    const LayoutState none = laidOut(pages(p(u"a")));
    CHECK_FALSE(Geometry(none).hitTest(0, {pt(10), pt(55)}, RegionKind::Note));
    CHECK(found(Geometry(none).areaAt(0, {pt(10), pt(55)})).kind == RegionKind::Body);
}

TEST_CASE("a drag out of a note over other pages goes to its end or its start") {
    const LayoutState state = laidOut(
        withNotes(pages(named('x', 6), p({r(u"a"), noteRef(1)}), named('y', 9)), {3})); // on the second page
    REQUIRE(state.pages.size() > 2);
    REQUIRE(state.pages[1]->notes.size() == 1);
    const Geometry geometry(state);
    for (const double y : {0., 35., 70.}) {
        INFO("at " << y);
        const auto on = [&](std::size_t page) {
            return found(geometry.hitTest(page, {pt(20), pt(y)}, RegionKind::Note, StoryId{100})).position;
        };
        CHECK(on(0) == Position{{100}, 0});
        CHECK(on(2) == Position{{100}, 8}); // "A1\nA2\nA3"
    }
}

TEST_CASE("the caret in a note is where its text is, on each of its pages") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    const PageRect first = found(geometry.caretRect({{{200}, 1}, Before}));
    CHECK(first.page == 1);
    CHECK(first.rect.x == pt(10 + 5 + 5)); // behind the number
    CHECK(first.rect.y == pt(30));
    const PageRect last = found(geometry.caretRect({{{200}, 12}, Before}));
    CHECK(last.page == 2);
    CHECK(last.rect.x == pt(10));
    CHECK(last.rect.y == pt(50));
    CHECK_FALSE(geometry.caretRect({{{300}, 0}, Before}));
}

TEST_CASE("a place in a note that is on no page yet has no caret") {
    // One paragraph is on the first page and the start of the second one; a third begins on a later page.
    const Document document = withNote(pages(p({r(u"a1"), noteRef(1)}), named('b', 4)), 1,
                                       blocks(named('A', 1), named('B', 6), named('C', 1)));
    FakeShaper shaper;
    FlowCache cache(shaper);
    LayoutJob job({}, document, computeDerivedData(document), cache);
    while (job.state().pages.empty())
        job.step();
    REQUIRE(notesIn(job.state()) == Texts{"a1 ~ 1:A1 B1 B2.."});
    const LayoutState state = job.state();
    const Geometry geometry(state);
    const auto rectOf = [&](std::uint64_t block, std::uint32_t offset) {
        return geometry.caretRect({{{block}, offset}, Before});
    };
    CHECK(rectOf(100, 2));
    CHECK(rectOf(101, 4)); // in its second line
    CHECK_FALSE(rectOf(101, 16));
    CHECK_FALSE(rectOf(102, 0));
    const LayoutState all = laidOut(document);
    CHECK(Geometry(all).caretRect({{{101}, 16}, Before}));
    CHECK(Geometry(all).caretRect({{{102}, 0}, Before}));
}

TEST_CASE("the keys stay in a note, and go over its pages") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    const std::vector<Caret> down = walk(geometry, {{{200}, 0}, After}, Move::Down, 100);
    CHECK(down.size() == 5);
    CHECK(found(geometry.caretRect(down.back())).page == 2);
    const std::vector<Caret> right = walk(geometry, {{{200}, 0}, After}, Move::Right, 100);
    CHECK(right.size() == 15);
    CHECK(right.back().position == Position{{200}, 14});
    CHECK(walk(geometry, right.back(), Move::Left, 100).size() == 15);
    CHECK(walk(geometry, down.back(), Move::Up, 100).size() == 5);
}

TEST_CASE("a selection in a note shows on all of its pages, and one in the body in no note") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    const std::vector<PageRect> all = geometry.selectionRects({{{200}, 0}, {{200}, 14}});
    CHECK(all.size() >= 5);
    CHECK(all.front().page == 1);
    CHECK(all.front().rect.y == pt(30));
    CHECK(all.back().page == 2);
    CHECK(all.back().rect.y == pt(50));
    for (const PageRect& each : geometry.selectionRects({{{1}, 0}, {{2}, 3}}))
        CHECK(each.rect.y < pt(41));
}

TEST_CASE("from a reference to its note, and back") {
    const LayoutState state = threePages();
    const Geometry geometry(state);
    CHECK(found(geometry.acrossNote({{1}, 2})).position == Position{{100}, 0});
    CHECK(found(geometry.acrossNote({{1}, 3})).position == Position{{100}, 0});
    CHECK_FALSE(geometry.acrossNote({{1}, 1}));
    CHECK_FALSE(geometry.acrossNote({{7}, 0}));
    CHECK(found(geometry.acrossNote({{200}, 7})).position == Position{{2}, 3});
    // Behind the space that a note begins with, where the caret is in a new one.
    const LayoutState spaced = laidOut(withNote(pages(p({r(u"a"), noteRef(1)})), 1, blocks(p(u" note"))));
    CHECK(found(Geometry(spaced).acrossNote({{1}, 1})).position == Position{{100}, 1});
}

TEST_CASE("each place in the notes of random documents has a caret, and a click finds it") {
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const LayoutState state =
            laidOut(withRandomNotes(inSection(doc(named('a', 6), named('b', 9),
                                                  fixedTable({40}, row(cell(named('c', 3)))), named('d', 4)),
                                              columned(1 + seed % 2, section(100, 90))),
                                    random));
        checkClicks(state);
        const Geometry geometry(state);
        for (std::size_t page = 0; page < state.pages.size(); ++page)
            for (const PlacedNote& note : state.pages[page]->notes)
                for (std::uint32_t i = 0; i < note.items; ++i) {
                    const PlacedFragment& item = state.pages[page]->items[note.firstItem + i];
                    for (const PlacedLine& line : item.fragment->lines) {
                        const Point middle{item.origin.x + pt(12),
                                           item.origin.y + line.y + line.line->height / 2};
                        const Caret caret = found(geometry.hitTest(page, middle, RegionKind::Note));
                        REQUIRE(caret.position.block == item.fragment->block);
                        const PageRect place = found(geometry.caretRect(caret));
                        REQUIRE(place.page == page);
                        REQUIRE(place.rect.y < middle.y);
                        REQUIRE(place.rect.y + place.rect.height > middle.y);
                    }
                }
    }
}
