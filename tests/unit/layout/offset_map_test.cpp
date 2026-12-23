#include "layout/offset_map.h"

#include "core/text/graphemes.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using namespace de;

namespace {

using Offsets = std::vector<std::uint32_t>;

Offsets toDisplay(const OffsetMap& map, std::uint32_t last) {
    Offsets result;
    for (std::uint32_t x = 0; x <= last; ++x)
        result.push_back(map.toDisplay(x));
    return result;
}
Offsets toModel(const OffsetMap& map, std::uint32_t last, Side side) {
    Offsets result;
    for (std::uint32_t d = 0; d <= last; ++d)
        result.push_back(map.toModel(d, side));
    return result;
}

} // namespace

TEST_CASE("an empty paragraph has one place") {
    for (const OffsetMap& map : {OffsetMap(), OffsetMap(u"")}) {
        CHECK(toDisplay(map, 2) == Offsets{0, 0, 0});
        CHECK(toModel(map, 2, Side::Before) == Offsets{0, 0, 0});
        CHECK(toModel(map, 2, Side::After) == Offsets{0, 0, 0});
    }
}

TEST_CASE("text that is shown as it is keeps its offsets, and those behind the end count as the end") {
    OffsetMap map(u"abc");
    map.append(1, 1);
    map.append(2, 2);
    CHECK(toDisplay(map, 5) == Offsets{0, 1, 2, 3, 3, 3});
    CHECK(toModel(map, 5, Side::Before) == Offsets{0, 1, 2, 3, 3, 3});
    CHECK(toModel(map, 5, Side::After) == Offsets{0, 1, 2, 3, 3, 3});
}

TEST_CASE("all offsets around hidden text are one place, which leads back to its start or its end") {
    OffsetMap map(u"ab123cd45");
    map.append(2, 2);
    map.append(1, 0);
    map.append(2, 0);
    map.append(2, 2);
    map.append(2, 0);
    CHECK(toDisplay(map, 9) == Offsets{0, 1, 2, 2, 2, 2, 3, 4, 4, 4});
    CHECK(toModel(map, 4, Side::Before) == Offsets{0, 1, 2, 6, 7});
    CHECK(toModel(map, 4, Side::After) == Offsets{0, 1, 5, 6, 9});
}

TEST_CASE("a paragraph of hidden text only has one place") {
    OffsetMap map(u"abc");
    map.append(3, 0);
    CHECK(toDisplay(map, 3) == Offsets{0, 0, 0, 0});
    CHECK(map.toModel(0, Side::Before) == 0);
    CHECK(map.toModel(0, Side::After) == 3);
}

TEST_CASE("a field is one unit of the model: a place inside its text leads to one of its ends") {
    OffsetMap map(u"a\uFFFC\uFFFCb");
    map.append(1, 1);
    map.append(1, 3);
    map.append(1, 2);
    map.append(1, 1);
    CHECK(toDisplay(map, 4) == Offsets{0, 1, 4, 6, 7});
    CHECK(toModel(map, 7, Side::Before) == Offsets{0, 1, 1, 1, 2, 2, 3, 4});
    CHECK(toModel(map, 7, Side::After) == Offsets{0, 1, 2, 2, 2, 3, 3, 4});
}

TEST_CASE("a field that shows nothing is like hidden text, also beside another field") {
    OffsetMap map(u"\uFFFC\uFFFC\uFFFC");
    map.append(1, 0);
    map.append(1, 2);
    map.append(1, 0);
    CHECK(toDisplay(map, 3) == Offsets{0, 0, 2, 2});
    CHECK(toModel(map, 2, Side::Before) == Offsets{0, 1, 2});
    CHECK(toModel(map, 2, Side::After) == Offsets{1, 2, 3});
}

TEST_CASE("the way back never ends inside a grapheme") {
    // An accent, a pair of surrogates, and a newline that nothing joins.
    OffsetMap map(u"e\u0301\U0001F469\n\u0301");
    map.append(6, 6);
    CHECK(toModel(map, 6, Side::Before) == Offsets{0, 0, 2, 2, 4, 5, 6});
    CHECK(toModel(map, 6, Side::After) == Offsets{0, 2, 2, 4, 4, 5, 6});
}

TEST_CASE("a grapheme of which a part is hidden still has no caret inside") {
    OffsetMap map(u"ae\u0301b"); // the accent is hidden
    map.append(2, 2);
    map.append(1, 0);
    map.append(1, 1);
    CHECK(toDisplay(map, 4) == Offsets{0, 1, 2, 2, 3});
    CHECK(toModel(map, 3, Side::Before) == Offsets{0, 1, 3, 4});
    CHECK(toModel(map, 3, Side::After) == Offsets{0, 1, 3, 4});

    OffsetMap middle(
        u"e\u0301\u0302b"); // the first accent is hidden: no stop has the place in front of the second
    middle.append(1, 1);
    middle.append(1, 0);
    middle.append(2, 2);
    CHECK(middle.toModel(1, Side::Before) == 0);
    CHECK(middle.toModel(1, Side::After) == 3);
}

TEST_CASE("the caret stops are the grapheme boundaries of the whole text") {
    constexpr std::u16string_view pieces[] = {
        u"a",      u"\r",     u"\n",     u"\u0301", u"\u200D", u"\U0001F469", u"\U0001F1EB", u"\U0001F1F7",
        u"\u0915", u"\u094D", u"\u1100", u"\u1161", u"\uFFFC", u"\xD83D",     u"\xDC69",     u"\u0600"};
    std::mt19937 random(20261222); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    for (int round = 0; round < 3000; ++round) {
        std::u16string text;
        for (std::size_t count = random() % 12; count > 0; --count)
            text += pieces[random() % std::size(pieces)];
        const auto length = static_cast<std::uint32_t>(text.size());
        OffsetMap map(text);
        map.append(length, length);
        for (std::uint32_t x = 0; x <= length; ++x) {
            const bool isStop = x == 0 || nextGrapheme(text, x - 1) == x;
            INFO("round " << round << " offset " << x);
            REQUIRE((map.toModel(x, Side::Before) == x) == isStop);
            REQUIRE((map.toModel(x, Side::After) == x) == isStop);
        }
    }
}

// The timeout of the tests catches a quadratic walk.
TEST_CASE("a long row of flags takes linear time") {
    std::u16string text;
    for (int i = 0; i < 200'000; ++i)
        text += u"\U0001F1EB\U0001F1F7";
    const auto length = static_cast<std::uint32_t>(text.size());
    OffsetMap map(text);
    map.append(length, length);
    CHECK(map.toModel(length - 3, Side::Before) == length - 4);
    CHECK(map.toModel(length - 3, Side::After) == length);
}
