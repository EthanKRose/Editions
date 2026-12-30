#include "layout/geometry.h"

#include "support/carets.h"
#include "support/floats.h"
#include "support/pages.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Carets, clicks and selections in lines that floats cut into parts. With FakeShaper a letter is 5 points
// wide.

using namespace de;
using namespace de::test;

namespace {

LayoutState wide(Paragraph paragraph) {
    Document document = doc(std::move(paragraph));
    document.finalSection = ref(section(320, 200)); // the text is 300 wide, from 10 on
    return laidOut(document);
}
std::u16string words(int count) {
    std::u16string result;
    for (int i = 0; i < count; ++i)
        result += u"abcd ";
    return result;
}
// 100 to 200 of the text, for three lines.
Piece middle() { return floating(100, 25, WrapMode::Square, 100); }

Caret hit(const LayoutState& state, double x, double y) {
    return found(Geometry(state).hitTest(0, {pt(x), pt(y)}));
}

} // namespace

TEST_CASE("a click in the gap beside a float goes to the closer side of it") {
    const LayoutState state = wide(p({middle(), r(words(30))}));
    // The first line has 1 to 21 to the left of the float and 21 to 41 to the right.
    CHECK(hit(state, 10 + 120, 15) == Caret{{{1}, 21}, Affinity::Before});
    CHECK(hit(state, 10 + 180, 15) == Caret{{{1}, 21}, Affinity::After});
    const Geometry geometry(state);
    CHECK(found(geometry.caretRect({{{1}, 21}, Affinity::Before})).rect.x == pt(110));
    CHECK(found(geometry.caretRect({{{1}, 21}, Affinity::After})).rect.x == pt(210));
}

TEST_CASE("a selection beside a float has a part on each side of it") {
    const LayoutState state = wide(p({middle(), r(words(30))}));
    const std::vector<PageRect> rects = Geometry(state).selectionRects({{{1}, 16}, {{1}, 26}});
    REQUIRE(rects.size() == 2);
    CHECK(rects[0].rect == Rect{pt(85), pt(10), pt(25), pt(10)});
    CHECK(rects[1].rect == Rect{pt(210), pt(10), pt(25), pt(10)});
}

TEST_CASE("carets beside floats keep to the rules of all carets") {
    const std::u16string hebrew = u"\u05d0\u05d1\u05d2 \u05d3\u05d4 \u05d5\u05d6\u05d7\u05d8 ";
    std::u16string right;
    for (int i = 0; i < 14; ++i)
        right += hebrew;
    for (const bool isRight : {false, true})
        for (const Alignment alignment : {Alignment::Start, Alignment::Center, Alignment::Justify}) {
            INFO("right " << isRight << ", alignment " << static_cast<int>(alignment));
            ParagraphProps props = only(&ParagraphProps::alignment, alignment);
            props.rightToLeft = isRight;
            const std::u16string text = isRight ? right : words(30);
            const LayoutState state =
                wide(with(props, p({r(text.substr(0, 30)), middle(), r(u"\t"), image(12, 14),
                                    r(text.substr(30)), floating(30, 12, WrapMode::InFront, 20, 30)})));
            checkClicks(state);
            checkSelections(state);
            checkArrows(state, isRight);
        }
}

TEST_CASE("carets of random documents with floats keep to the rules") {
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const Document document = withRandomFloats(
            onWidePages(doc(p(words(20)), p({r(u"ab\tcd "), image(9, 9), r(words(12))}), p(words(8))),
                        random),
            1, random);
        const LayoutState state = laidOut(document);
        checkClicks(state);
        checkSelections(state);
        checkArrows(state, false);
    }
}
