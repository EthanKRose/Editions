#include "layout/geometry.h"

#include "layout/page_builder.h"
#include "property/start_document.h"
#include "support/carets.h"
#include "support/fake_shaper.h"
#include "support/pages.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

// The body of a page is 100 by 50 points at 10, 10; a letter is 5 wide and a line 10 high.

using namespace de;
using namespace de::test;

namespace {

using enum Affinity;

LayoutState laidOut(const Document& document) {
    FakeShaper shaper;
    return layoutAll(document, computeDerivedData(document), shaper);
}

Caret at(std::uint64_t block, std::uint32_t offset, Affinity affinity = After) {
    return {{{block}, offset}, affinity};
}

// Page, and x and y in points from the corner of the body.
struct Spot {
    std::size_t page = 0;
    double x = 0, y = 0;
    bool operator==(const Spot&) const = default;
};
Spot spot(const LayoutState& state, const Caret& caret) {
    const PageRect shown = found(Geometry(state).caretRect(caret));
    return {shown.page, toPoints(shown.rect.x) - 10, toPoints(shown.rect.y) - 10};
}
std::optional<Caret> click(const LayoutState& state, double x, double y, std::size_t page = 0) {
    return Geometry(state).hitTest(page, {pt(x + 10), pt(y + 10)});
}

struct Box {
    double x = 0, y = 0, width = 0, height = 0;
    bool operator==(const Box&) const = default;
};
std::vector<Box> selected(const LayoutState& state, Position anchor, Position head) {
    std::vector<Box> result;
    for (const PageRect& each : Geometry(state).selectionRects({anchor, head}))
        result.push_back({toPoints(each.rect.x) - 10, toPoints(each.rect.y) - 10, toPoints(each.rect.width),
                          toPoints(each.rect.height)});
    return result;
}

std::vector<std::uint32_t> offsets(const std::vector<Caret>& carets) {
    std::vector<std::uint32_t> result;
    result.reserve(carets.size());
    for (const Caret& caret : carets)
        result.push_back(caret.position.offset);
    return result;
}
using Offsets = std::vector<std::uint32_t>;

ParagraphProps rightToLeft(bool isRight = true) { return only(&ParagraphProps::rightToLeft, isRight); }

// It would not live as long as the answers.
static_assert(!std::is_constructible_v<Geometry, LayoutState>);

} // namespace

TEST_CASE("the caret stands beside its letter, and a click finds the closest place") {
    const LayoutState state = laidOut(pages(p(u"abc"), p(u"de")));
    CHECK(spot(state, at(1, 0)) == Spot{0, 0, 0});
    CHECK(spot(state, at(1, 2, Before)) == Spot{0, 10, 0});
    CHECK(spot(state, at(2, 2)) == Spot{0, 10, 10});
    CHECK(found(Geometry(state).caretRect(at(1, 1))).rect == Rect{pt(15), pt(10), 0, pt(10)});
    CHECK(click(state, 2, 5) == at(1, 0));
    CHECK(click(state, 3, 5) == at(1, 1, Before));
    CHECK(click(state, -50, 15) == at(2, 0));
    CHECK(click(state, 90, -50) == at(1, 3, Before));
    CHECK(click(state, 90, 500) == at(2, 2, Before));
    CHECK_FALSE(Geometry(state).caretRect(at(77, 0)));
    CHECK(Geometry(state).caretRect(at(1, 99)) == Geometry(state).caretRect(at(1, 3)));
}

TEST_CASE("both sides of the end of a line that goes on in the next one") {
    const LayoutState state = laidOut(pages(p(std::u16string(30, u'x')), p(u"ab\ncd")));
    CHECK(spot(state, at(1, 20, Before)) == Spot{0, 100, 0});
    CHECK(spot(state, at(1, 20, After)) == Spot{0, 0, 10});
    CHECK(click(state, 100, 5) == at(1, 20, Before));
    CHECK(click(state, 0, 15) == at(1, 20, After));
    // A line break has only one side on each line.
    CHECK(spot(state, at(2, 2)) == Spot{0, 10, 20});
    CHECK(spot(state, at(2, 3, Before)) == Spot{0, 0, 30});
    // The keys pass the place once.
    const Geometry geometry(state);
    CHECK(geometry.moveCaret(at(1, 19), Move::Right) == at(1, 20, After));
    CHECK(geometry.moveCaret(at(1, 20, Before), Move::Right).position.offset == 21);
    CHECK(geometry.moveCaret(at(1, 20, After), Move::Left).position.offset == 19);
    CHECK(geometry.moveCaret(at(1, 20, Before), Move::Left).position.offset == 19);
}

TEST_CASE("empty lines, breaks at the end and other lines without text have a caret") {
    ParagraphProps props = only(&ParagraphProps::alignment, Alignment::Center);
    const LayoutState state = laidOut(pages(with(props, p()), p(u"a\n"), p({r(u"b"), obj(Break{})}), p()));
    CHECK(spot(state, at(1, 0)) == Spot{0, 50, 0});
    CHECK(spot(state, at(2, 1)) == Spot{0, 5, 10});
    CHECK(spot(state, at(2, 2)) == Spot{0, 0, 20});
    CHECK(spot(state, at(3, 1)) == Spot{0, 5, 30});
    CHECK(spot(state, at(3, 2)) == Spot{0, 5, 30}); // behind the page break, which has no line after it
    CHECK(spot(state, at(4, 0)) == Spot{1, 0, 0});
    checkClicks(state);
    checkArrows(state, false);
}

TEST_CASE("both sides of a change of direction") {
    // Shown as: a b G B A c d
    const LayoutState state = laidOut(pages(p(u"ab\u05D0\u05D1\u05D2cd")));
    CHECK(spot(state, at(1, 2, Before)) == Spot{0, 10, 0});
    CHECK(spot(state, at(1, 2, After)) == Spot{0, 25, 0});
    CHECK(spot(state, at(1, 5, Before)) == Spot{0, 10, 0});
    CHECK(spot(state, at(1, 5, After)) == Spot{0, 25, 0});
    CHECK(spot(state, at(1, 3)) == Spot{0, 20, 0});
    CHECK(click(state, 11, 5) == at(1, 5, Before));
    CHECK(click(state, 9, 5) == at(1, 2, Before));
    CHECK(click(state, 24, 5) == at(1, 2, After));
    CHECK(offsets(walk(Geometry(state), at(1, 0), Move::Right, 20)) == Offsets{0, 1, 2, 4, 3, 5, 6, 7});
    CHECK(offsets(walk(Geometry(state), at(1, 7), Move::Left, 20)) == Offsets{7, 6, 5, 3, 4, 2, 1, 0});
}

TEST_CASE("numbers that end a line in text of the other direction") {
    // Shown as: a 1 2 B A. Behind the 2 is also a place in the middle of the line.
    const LayoutState state = laidOut(pages(p(u"a\u05D0\u05D112")));
    CHECK(offsets(walk(Geometry(state), at(1, 0), Move::Right, 20)) == Offsets{0, 3, 4, 5, 2, 1});
}

TEST_CASE("left and right visit every place once in visual order") {
    for (const std::u16string text :
         {u"abc def", u"\u05D0\u05D1 cd", u"ab \u05D0\u05D1", u"\u05D0\u05D1", u"a \u05D0\u05D1 12 \u05D2 b",
          u"\u05D0 12", u"\u05D0\u05D1 cd ef gh \u05D2\u05D3 \u05D4 ij kl \u05D5\u05D6\u05D7 mn op qr st",
          u"e\u0301x\u0301 \U0001F469\u200D\U0001F469"})
        for (const bool isRight : {false, true}) {
            const ParagraphProps props = rightToLeft(isRight);
            const LayoutState state = laidOut(pages(with(props, p(text)), with(props, p(text))));
            checkClicks(state);
            checkArrows(state, isRight);
        }
}

TEMPLATE_TEST_CASE_SIG("random mixed text on many lines and pages", "", ((std::uint32_t part), part), 0, 1,
                       2) {
    std::mt19937 random(7 + part); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    for (int round = 0; round < 20; ++round) {
        INFO("round " << round);
        const ParagraphProps props = rightToLeft(round % 2 != 0);
        const auto text = [&random] {
            constexpr std::u16string_view pieces[] = {
                u"a", u"bc", u" ", u" ", u"\u05D0", u"\u05D1\u05D2", u"12", u"e\u0301", u"\n", u"."};
            std::u16string result;
            for (std::size_t count = random() % 60; count > 0; --count)
                result += pieces[random() % std::size(pieces)];
            return result;
        };
        const LayoutState state = laidOut(pages(
            with(props, p({r(text()), seq(), r(text()), obj(Image{}), r(text())})), with(props, p(text()))));
        checkClicks(state);
        checkSelections(state);
        checkArrows(state, round % 2 != 0);

        // The parts of a field in two directions, all on one line: a click on the start of a line that begins
        // inside of a field goes back to its beginning.
        std::u16string value = text();
        std::ranges::replace(value, u'\n', u'.');
        Document wide =
            pages(with(props, p({r(text()), field(FieldKind::Page, u"PAGE", {}, value), r(text())})));
        wide.finalSection = ref(section(1500, 50));
        const LayoutState fields = laidOut(wide);
        checkClicks(fields);
        checkSelections(fields);
    }
}

TEST_CASE("any document takes clicks and keys anywhere") {
    for (std::uint32_t seed = 1; seed <= 40; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const LayoutState state = laidOut(withLayout(property::startDocument(seed), random));
        const Geometry geometry(state);
        const std::vector<Position> all = caretsOf(state);
        for (const Position& position : all)
            REQUIRE(geometry.caretRect({position, Before}));
        const auto isPlace = [&all](const Caret& caret) {
            return std::ranges::find(all, caret.position) != all.end();
        };
        for (int i = 0; i < 300; ++i) {
            const std::size_t page = random() % state.pages.size();
            const auto somewhere = [&random](Emu size) {
                return static_cast<Emu>(random() % 1000) * size / 800 - size / 10;
            };
            const Caret hit = found(geometry.hitTest(
                page, {somewhere(state.pages[page]->width), somewhere(state.pages[page]->height)}));
            REQUIRE(isPlace(hit));
            const Caret moved = geometry.moveCaret(hit, static_cast<Move>(random() % 10), pt(20));
            REQUIRE(isPlace(moved));
        }
        // Each key gets from one end to the other, or stops at a change of the direction of paragraphs.
        const Caret start{all.front(), After};
        const Caret end = geometry.moveCaret(start, Move::DocumentEnd);
        CHECK(end.position == all.back());
        CHECK(geometry.moveCaret(end, Move::DocumentStart).position == all.front());
        // From hidden text too, a key leads to a place that shows.
        for (const Leaf& leaf : state.leaves->all) {
            const auto isIn = [&leaf](const Position& each) { return each.block == leaf.id(); };
            if (!leaf.paragraph || std::ranges::any_of(all, isIn))
                continue;
            const auto length = static_cast<std::uint32_t>((*leaf.paragraph)->text.size());
            const Caret anywhere{{leaf.id(), static_cast<std::uint32_t>(random() % (length + 1))}, After};
            REQUIRE(geometry.caretRect(anywhere));
            REQUIRE(isPlace(geometry.moveCaret(anywhere, static_cast<Move>(random() % 10), pt(20))));
            const auto last = static_cast<std::ptrdiff_t>(random() % all.size());
            for (const PageRect& each :
                 geometry.selectionRects({anywhere.position, all[static_cast<std::size_t>(last)]}))
                REQUIRE(each.rect.height > 0);
        }
        std::size_t steps = 0;
        for (Caret caret = start; steps < 10'000; ++steps) {
            const Caret next = geometry.moveCaret(caret, Move::Down, pt(20));
            if (next == caret)
                break;
            caret = next;
        }
        CHECK(steps < 10'000);
    }
}

TEST_CASE("one letter with very many marks is one step, and a very long word has a caret at each letter") {
    const LayoutState state =
        laidOut(pages(p(u"a" + std::u16string(20'000, u'\u0301') + u"b"), p(std::u16string(20'000, u'x'))));
    const Geometry geometry(state);
    CHECK(offsets(walk(geometry, at(1, 0), Move::Right, 3)) == Offsets{0, 20'001, 20'002, 0});
    CHECK(spot(state, at(1, 20'001)) == Spot{0, 5, 0});
    CHECK(geometry.moveCaret(at(2, 9'999), Move::Right) == at(2, 10'000));
    CHECK(spot(state, at(2, 10'001)) == Spot{100, 5, 10}); // line 500 behind the one of the first paragraph
}

TEST_CASE("up and down keep the wanted place over short lines and page ends") {
    const LayoutState state =
        laidOut(pages(p(u"aaaaaaaaaa"), p(u"b"), rows(2), p(u"cccccccccc"), opaque(), p(u"dddddddddd")));
    REQUIRE(state.pages.size() == 2); // the box takes three lines
    const Geometry geometry(state);
    std::vector<Caret> seen{at(1, 7)};
    for (int i = 0; i < 6; ++i)
        seen.push_back(geometry.moveCaret(seen.back(), Move::Down, pt(45)));
    CHECK(offsets(seen) == Offsets{7, 1, 1, 3, 7, 7, 7});
    CHECK(seen[5].position.block == BlockId{6}); // over the box, on the next page
    CHECK(seen[6] == seen[5]);                   // there is no line below
    for (std::size_t i = 5; i > 0; --i) {
        const Caret up = geometry.moveCaret(seen[i], Move::Up, pt(45));
        CHECK(up.position == seen[i - 1].position);
    }
    CHECK(geometry.moveCaret(seen[0], Move::Up, pt(45)) == seen[0]);
}

TEST_CASE("the ends of lines and of the document, and words") {
    const LayoutState state = laidOut(pages(p(u"one two three four five"), p(), p(u"last, word")));
    const Geometry geometry(state);
    using enum Move;
    CHECK(geometry.moveCaret(at(1, 6), LineStart) == at(1, 0));
    CHECK(geometry.moveCaret(at(1, 6), LineEnd) == at(1, 19, Before)); // the spaces hang
    CHECK(geometry.moveCaret(at(1, 19, Before), LineEnd) == at(1, 19, Before));
    CHECK(geometry.moveCaret(at(1, 19, Before), LineStart) == at(1, 0));
    CHECK(geometry.moveCaret(at(1, 19, After), LineStart) == at(1, 19));
    CHECK(geometry.moveCaret(at(1, 20), LineEnd).position.offset == 23);
    CHECK(geometry.moveCaret(at(2, 0), LineEnd).position == Position{{2}, 0});
    CHECK(geometry.moveCaret(at(2, 0), DocumentStart) == at(1, 0));
    CHECK(geometry.moveCaret(at(2, 0), DocumentEnd).position == Position{{3}, 10});
    CHECK(offsets(walk(geometry, at(1, 5), WordRight, 20)) == Offsets{5, 7, 13, 18, 23, 0, 0, 4, 5, 10});
    CHECK(offsets(walk(geometry, at(3, 8), WordLeft, 20)) == Offsets{8, 6, 4, 0, 0, 23, 19, 14, 8, 4, 0});

    // A hidden word is passed with the next one.
    const RunProps hidden = only(&RunProps::hidden, true);
    const LayoutState partly = laidOut(pages(p({r(u"ab"), r(u" xx", hidden), r(u" cd")})));
    CHECK(offsets(walk(Geometry(partly), at(1, 0), WordRight, 9)) == Offsets{0, 2, 8});
    CHECK(offsets(walk(Geometry(partly), at(1, 8), WordLeft, 9)) == Offsets{8, 6, 0});

    const LayoutState right = laidOut(pages(with(rightToLeft(), p(u"\u05D0\u05D1 \u05D2\u05D3"))));
    CHECK(Geometry(right).moveCaret(at(1, 0), WordLeft).position.offset == 2);
    CHECK(Geometry(right).moveCaret(at(1, 5), WordRight).position.offset == 3);
}

TEST_CASE("a field is one, wherever it breaks") {
    // "a" and 1 and "b", then a field over three lines.
    const LayoutState state =
        laidOut(pages(p({r(u"a"), field(FieldKind::Page, u"PAGE", {}, u"123"), r(u"b")}),
                      p({r(u"a"), field(FieldKind::Page, u"PAGE", {}, std::u16string(50, u'9')), r(u"b")})));
    CHECK(spot(state, at(1, 1)) == Spot{0, 5, 0});
    CHECK(spot(state, at(1, 2)) == Spot{0, 20, 0});
    CHECK(click(state, 12, 5) == at(1, 1));
    CHECK(click(state, 13, 5) == at(1, 2, Before)); // the closer half
    CHECK(offsets(walk(Geometry(state), at(1, 0), Move::Right, 20)) == Offsets{0, 1, 2, 3, 0, 1, 2, 3});
    const Geometry geometry(state);
    CHECK(spot(state, at(2, 2)) == Spot{0, 55, 30});
    CHECK(found(click(state, 10, 25)).position.offset == 1); // the line in the middle is all of the field
    CHECK(found(click(state, 90, 25)).position.offset == 2);
    CHECK(geometry.moveCaret(at(2, 1), Move::Down, pt(12)).position.offset == 2); // does not stay above it
    CHECK(geometry.moveCaret(at(2, 3), Move::Up, pt(12)).position.offset == 1);
    CHECK(geometry.moveCaret(at(2, 3), Move::LineStart).position.offset == 2);
    CHECK(geometry.moveCaret(at(2, 1), Move::LineEnd).position.offset == 1);
}

TEST_CASE("a mark that joins the value of a field, and hidden text") {
    const LayoutState state =
        laidOut(pages(p({field(FieldKind::Page, u"PAGE", {}, u"12"), r(u"\u0301b")}),
                      p({r(u"ab"), r(u"xx", only(&RunProps::hidden, true)), r(u"cd")})));
    CHECK(spot(state, at(1, 1)) == Spot{0, 10, 0}); // the mark is on the 2
    CHECK(spot(state, at(1, 2)) == Spot{0, 10, 0});
    CHECK(spot(state, at(2, 2)) == spot(state, at(2, 4)));
    CHECK(offsets(walk(Geometry(state), at(2, 0), Move::Right, 20)) == Offsets{0, 1, 2, 5, 6});
    CHECK(Geometry(state).moveCaret(at(2, 4), Move::Right).position.offset == 5);
    CHECK(Geometry(state).moveCaret(at(2, 4), Move::Left).position.offset == 1);
}

TEST_CASE("a letter that becomes two capitals has no caret inside and is selected whole") {
    const RunProps caps = only(&RunProps::caps, true);
    const LayoutState state =
        laidOut(pages(p({r(u"a\u00DFb", caps)}), p({r(std::u16string(19, u'x') + u"\u00DFy", caps)})));
    CHECK(spot(state, at(1, 1)) == Spot{0, 5, 0});
    CHECK(spot(state, at(1, 2)) == Spot{0, 15, 0});
    CHECK(click(state, 9, 5) == at(1, 1));
    CHECK(click(state, 11, 5) == at(1, 2, Before));
    CHECK(selected(state, {{1}, 1}, {{1}, 2}) == std::vector<Box>{{5, 0, 10, 10}});
    CHECK(offsets(walk(Geometry(state), at(1, 0), Move::Right, 3)) == Offsets{0, 1, 2, 3});
    // There is room for one of the two at the end of a line, so both are on the next.
    CHECK(spot(state, at(2, 19)) == Spot{0, 0, 20});
    CHECK(spot(state, at(2, 19, Before)) == Spot{0, 95, 10});
    CHECK(spot(state, at(2, 20)) == Spot{0, 10, 20});
    CHECK(selected(state, {{2}, 19}, {{2}, 20}) == std::vector<Box>{{0, 20, 10, 10}});
    checkClicks(state);
}

TEST_CASE("carets, clicks and justified lines follow stretched letters") {
    const RunProps wide = only(&RunProps::scalePercent, 200u);
    const LayoutState state =
        laidOut(pages(p({r(u"ab", wide), r(u"c")}), with(only(&ParagraphProps::alignment, Alignment::Justify),
                                                         p({r(u"aa bb ccccccccc", wide)}))));
    CHECK(spot(state, at(1, 2)) == Spot{0, 20, 0});
    CHECK(click(state, 14, 5) == at(1, 1));
    CHECK(selected(state, {{1}, 1}, {{1}, 3}) == std::vector<Box>{{10, 0, 15, 10}});
    CHECK(spot(state, at(2, 5)) == Spot{0, 100, 10}); // "aa" and "bb" take 40, and the space the rest
    checkClicks(state);
}

TEST_CASE("a hidden paragraph has no place, and a caret in it is shown and moves on from beside it") {
    const LayoutState state = laidOut(pages(hidden(p(u"aa")), p(u"bb"), hidden(p(u"cc dd")), hidden(p()),
                                            rows(4), hidden(p(u"ee")), p(u"ff"), hidden(p(u"gg"))));
    REQUIRE(state.pages.size() == 2);
    const Geometry geometry(state);
    checkClicks(state);
    checkArrows(state, false);
    CHECK(spot(state, at(1, 1)) == Spot{0, 0, 0});
    CHECK(spot(state, at(3, 1)) == Spot{0, 10, 0});
    CHECK(spot(state, at(4, 0)) == Spot{0, 10, 0});
    CHECK(spot(state, at(6, 1)) == Spot{0, 5, 40}); // the page ends there
    CHECK(spot(state, at(8, 2)) == Spot{1, 10, 0});
    CHECK(click(state, 50, 500, 1) == at(7, 2, Before));

    using enum Move;
    const auto moved = [&](std::uint64_t block, Move move) {
        return geometry.moveCaret(at(block, 1), move).position;
    };
    CHECK(moved(3, Right) == Position{{5}, 0});
    CHECK(moved(3, Left) == Position{{2}, 1});
    CHECK(moved(1, Right) == Position{{2}, 1});
    CHECK(moved(1, Left) == Position{{2}, 0});
    CHECK(moved(8, Right) == Position{{7}, 2});
    CHECK(moved(3, WordRight) == Position{{5}, 0});
    CHECK(geometry.moveCaret(at(5, 0), WordLeft).position == Position{{2}, 2});
    CHECK(geometry.moveCaret(at(2, 2), WordRight).position == Position{{5}, 0});
    CHECK(moved(3, Down).block == BlockId{5});
    CHECK(geometry.moveCaret(at(5, 0), Up).position.block == BlockId{2});
    CHECK(moved(6, Up).block == BlockId{5});
    CHECK(moved(3, LineStart) == Position{{2}, 0});
    CHECK(moved(3, DocumentStart) == Position{{2}, 0});
    CHECK(moved(3, DocumentEnd) == Position{{7}, 2});

    // Selections that begin or end in hidden paragraphs, or are all in them.
    CHECK(selected(state, {{1}, 0}, {{2}, 1}) == std::vector<Box>{{0, 0, 5, 10}});
    CHECK(selected(state, {{2}, 1}, {{4}, 0}) == std::vector<Box>{{5, 0, 7.5, 10}});
    CHECK(selected(state, {{6}, 1}, {{8}, 1}) == std::vector<Box>{{0, 0, 12.5, 10}});
    CHECK(selected(state, {{3}, 0}, {{4}, 0}).empty());
}

TEST_CASE("a document of hidden paragraphs only has one place for the caret") {
    const LayoutState state = laidOut(pages(hidden(p(u"aa")), hidden(p(u"bb"))));
    CHECK(spot(state, at(1, 1)) == Spot{0, 0, 0});
    CHECK(spot(state, at(2, 2)) == Spot{0, 0, 0});
    CHECK(click(state, 50, 30) == at(2, 0));
    for (const Move move : {Move::Left, Move::Right, Move::WordLeft, Move::WordRight, Move::Up, Move::Down,
                            Move::LineStart, Move::LineEnd, Move::DocumentStart, Move::DocumentEnd})
        CHECK(Geometry(state).moveCaret(at(1, 2), move).position == Position{{2}, 0});
}

TEST_CASE("images, tabs, notes and boxes") {
    Image image;
    image.width = pt(30);
    image.height = pt(25);
    const LayoutState state = laidOut(
        pages(p({r(u"a"), obj(image), r(u"\tb"), obj(NoteRef{{2}, true}), r(u"c")}), opaque(), p(u"d")));
    CHECK(spot(state, at(1, 2, Before)) == Spot{0, 35, 0});
    CHECK(found(click(state, 19, 5)).position.offset == 1);
    CHECK(found(click(state, 21, 5)).position.offset == 2);
    checkArrows(state, false);
    // A click on the box goes to the closer text; keys pass it.
    REQUIRE(state.pages.size() == 2);
    CHECK(found(click(state, 0, 5, 1)).position.block == BlockId{3});
    CHECK(Geometry(state).moveCaret(at(1, 6), Move::Right).position == Position{{3}, 0});
    const LayoutState last = laidOut(pages(rows(5), opaque(), rows(3)));
    LayoutState part = last; // a page with nothing but a box, as while layout goes on
    PageLayout only = *last.pages[1];
    only.items.resize(1);
    part.pages[1] = ref(only);
    CHECK(found(click(part, 0, 5, 1)).position.block == BlockId{1});
    CHECK(click(laidOut(pages(opaque(), p(u"a"))), 0, 5) == at(2, 0)); // no text before it
    CHECK_FALSE(click(state, 0, 0, 9));
}

TEST_CASE("the caret is as high as its text, and stays in the line") {
    ParagraphProps props = only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Multiple, 480});
    LayoutState state = laidOut(pages(with(props, p({r(u"a"), r(u"b", only(&RunProps::size, pt(20)))}))));
    CHECK(found(Geometry(state).caretRect(at(1, 2))).rect == Rect{pt(25), pt(10), 0, pt(20)});
    state = laidOut(pages(with(props, p(u"a\tb"))));
    CHECK(found(Geometry(state).caretRect(at(1, 1, After))).rect.height == pt(10)); // before the tab
    CHECK(found(Geometry(state).caretRect(at(1, 2, Before))).rect.height == pt(10));
    props = only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, pt(4)});
    state = laidOut(pages(with(props, p(u"a\nb"))));
    CHECK(found(Geometry(state).caretRect(at(1, 2))).rect == Rect{pt(10), pt(14), 0, pt(4)});
    checkClicks(state);
}

TEST_CASE("the rectangles of a selection") {
    const LayoutState state =
        laidOut(pages(p(u"abcd"), p(u"ab\u05D0\u05D1\u05D2cd"), p(), opaque(), p(u"e")));
    CHECK(selected(state, {{1}, 1}, {{1}, 1}).empty());
    CHECK(selected(state, {{1}, 1}, {{1}, 3}) == std::vector<Box>{{5, 0, 10, 10}});
    CHECK(selected(state, {{1}, 3}, {{1}, 1}) == std::vector<Box>{{5, 0, 10, 10}}); // backwards
    // b and the first Hebrew letter, which stands on the right.
    CHECK(selected(state, {{2}, 1}, {{2}, 3}) == std::vector<Box>{{5, 10, 5, 10}, {20, 10, 5, 10}});
    // Over the ends of paragraphs, an empty one, and a page end with a box behind it.
    CHECK(selected(state, {{1}, 2}, {{5}, 1}) ==
          std::vector<Box>{
              {10, 0, 12.5, 10}, {0, 10, 37.5, 10}, {0, 20, 2.5, 10}, {0, 0, 100, 30}, {0, 30, 5, 10}});
    CHECK(selected(state, {{1}, 2}, {{2}, 0}) == std::vector<Box>{{10, 0, 12.5, 10}});
    CHECK(selected(state, {{1}, 2}, {{99}, 0}).empty());

    const LayoutState wrapped = laidOut(pages(p(std::u16string(30, u'x') + u"\ny")));
    CHECK(selected(wrapped, {{1}, 10}, {{1}, 32}) ==
          std::vector<Box>{{50, 0, 50, 10}, {0, 10, 52.5, 10}, {0, 20, 5, 10}});
    const LayoutState broken = laidOut(pages(p({r(u"a"), obj(Break{})}), p()));
    CHECK(selected(broken, {{1}, 0}, {{1}, 2}) == std::vector<Box>{{0, 0, 5, 10}});
    CHECK(selected(broken, {{1}, 0}, {{2}, 0}) == std::vector<Box>{{0, 0, 7.5, 10}});
    const LayoutState right = laidOut(pages(with(rightToLeft(), p(u"\u05D0\u05D1")), p()));
    CHECK(selected(right, {{1}, 0}, {{2}, 0}) == std::vector<Box>{{87.5, 0, 12.5, 10}});
}

TEST_CASE("the rectangles of a selection on some of the pages") {
    for (unsigned round = 0; round < 60; ++round) {
        std::mt19937 random(round);
        const LayoutState state = laidOut(property::startDocument(round, true));
        std::vector<Position> places;
        for (const Leaf& leaf : state.leaves->all)
            if (leaf.paragraph)
                for (const std::size_t offset : {std::size_t{0}, (*leaf.paragraph)->text.size()})
                    places.push_back({leaf.id(), static_cast<std::uint32_t>(offset)});
        const Selection selection{places[random() % places.size()], places[random() % places.size()]};
        const std::vector<PageRect> all = Geometry(state).selectionRects(selection);
        for (std::size_t first = 0; first <= state.pages.size(); ++first)
            for (std::size_t last = first; last <= state.pages.size() + 1; ++last) {
                std::vector<PageRect> expected;
                std::ranges::copy_if(all, std::back_inserter(expected), [&](const PageRect& each) {
                    return each.page >= first && each.page < last;
                });
                CAPTURE(round, first, last);
                REQUIRE(Geometry(state).selectionRects(selection, first, last) == expected);
            }
    }
}

TEST_CASE("spaces that hang over the end of a line keep the caret and the selection on the page") {
    const std::u16string spaces(60, u' ');
    LayoutState state = laidOut(pages(p(u"aaa" + spaces + u"b"), p(u"aaa" + spaces)));
    CHECK(spot(state, at(1, 10)) == Spot{0, 50, 0});
    CHECK(spot(state, at(1, 63, Before)) == Spot{0, 100, 0});
    CHECK(spot(state, at(1, 40)) == Spot{0, 100, 0});
    CHECK(spot(state, at(2, 63)) == Spot{0, 100, 20}); // also at the end of the paragraph
    CHECK(selected(state, {{1}, 1}, {{1}, 64}) == std::vector<Box>{{5, 0, 95, 10}, {0, 10, 5, 10}});
    CHECK(selected(state, {{1}, 40}, {{1}, 50}).empty());
    CHECK(selected(state, {{2}, 60}, {{2}, 63}).empty());
    CHECK(found(click(state, 200, 5)).position.offset == 40); // where it would be
    checkClicks(state);
    checkArrows(state, false);

    state = laidOut(pages(with(rightToLeft(), p(u"\u05D0\u05D0\u05D0" + spaces + u"\u05D1"))));
    CHECK(spot(state, at(1, 10)) == Spot{0, 50, 0});
    CHECK(spot(state, at(1, 63, Before)) == Spot{0, 0, 0});
    CHECK(selected(state, {{1}, 1}, {{1}, 64}) == std::vector<Box>{{0, 0, 95, 10}, {95, 10, 5, 10}});
    CHECK(found(click(state, -100, 5)).position.offset == 40);
    checkClicks(state);
    checkArrows(state, true);

    for (const bool isRight : {false, true}) { // the edge is inside of a space
        Document document = pages(with(rightToLeft(isRight), p(u"1" + spaces + u"1")));
        document.finalSection = ref(section(102, 50));
        checkClicks(laidOut(document));
    }

    // Text that reaches out of the region is still where it is, and so are the spaces before its end.
    state =
        laidOut(pages(p({r(u"a", only(&RunProps::size, pt(300))), r(u"  ")}),
                      with(only(&ParagraphProps::indentEnd, -pt(50)), p(std::u16string(28, u'x') + u"  y"))));
    CHECK(spot(state, at(1, 1)).x == 150);
    CHECK(spot(state, at(1, 3)).x == 150);
    CHECK(spot(state, at(2, 28)).x == 140);
    CHECK(spot(state, at(2, 30, Before)).x == 140);
}

TEST_CASE("a field in two directions leaves the text between its parts alone") {
    // Shown as: x _ a b _ D G _ B A _ y z, where a b _ and B A are the field.
    const LayoutState state = laidOut(pages(
        p({r(u"x "), field(FieldKind::Page, u"PAGE", {}, u"ab \u05D0\u05D1"), r(u" \u05D2\u05D3 yz")})));
    CHECK(selected(state, {{1}, 2}, {{1}, 3}) == std::vector<Box>{{10, 0, 15, 10}, {40, 0, 10, 10}});
    CHECK(selected(state, {{1}, 3}, {{1}, 6}) == std::vector<Box>{{25, 0, 15, 10}});
    CHECK(selected(state, {{1}, 0}, {{1}, 9}) == std::vector<Box>{{0, 0, 65, 10}});
    CHECK(click(state, 34, 5) == at(1, 4));
    CHECK(click(state, 26, 5) == at(1, 6, Before));
    for (const double x : {11, 24, 41, 49}) {
        const std::uint32_t offset = found(click(state, x, 5)).position.offset;
        CHECK((offset == 2 || offset == 3));
    }
    checkClicks(state);
}

TEST_CASE("pages that are not laid out yet") {
    const Document document = pages(rows(3), rows(14), rows(1));
    FakeShaper shaper;
    FlowCache cache(shaper);
    LayoutJob job({}, document, computeDerivedData(document), cache);
    const Geometry none(job.state());
    CHECK_FALSE(none.caretRect(at(1, 0)));
    while (job.state().pages.size() < 2)
        job.step();
    const LayoutState state = job.state();
    const Geometry geometry(state);
    CHECK(geometry.caretRect(at(2, 12))); // the last line on page 2
    CHECK_FALSE(geometry.caretRect(at(2, 16)));
    CHECK_FALSE(geometry.caretRect(at(3, 0)));
    CHECK(geometry.moveCaret(at(3, 0), Move::Left) == at(3, 0));
    CHECK(geometry.moveCaret(at(2, 12), Move::Down) == at(2, 12));
    CHECK(geometry.selectionRects({{{1}, 0}, {{3}, 0}}).size() == 10);
}
