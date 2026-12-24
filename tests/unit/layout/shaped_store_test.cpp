#include "layout/shaped_store.h"

#include "support/fake_shaper.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

std::vector<StyledSpan> spansOf(const std::u16string& text, Emu size) {
    StyledSpan span;
    span.end = static_cast<std::uint32_t>(text.size());
    span.font.size = size;
    return {span};
}

} // namespace

TEST_CASE("text is shaped once for each text, look and direction") {
    FakeShaper shaper, other;
    ShapedStore store;
    const std::u16string text = u"some text";
    const Ref<ShapedText> first = store.get(shaper, text, spansOf(text, 10), Direction::LeftToRight);
    CHECK(store.get(other, text, spansOf(text, 10), Direction::LeftToRight) == first);
    CHECK(shaper.shapings == 1);
    CHECK(other.shapings == 0); // also for the shaper of another thread
    CHECK(store.get(shaper, text, spansOf(text, 20), Direction::LeftToRight) != first);
    CHECK(store.get(shaper, text, spansOf(text, 20), Direction::RightToLeft) != first);
    CHECK(store.get(shaper, u"other", spansOf(u"other", 20), Direction::LeftToRight) != first);
    CHECK(shaper.shapings == 4);
}

TEST_CASE("shaped text has a limit, and what is in use stays") {
    FakeShaper shaper;
    constexpr std::size_t most = 20'000;
    ShapedStore store(most);
    const auto get = [&](const std::u16string& text) {
        store.get(shaper, text, spansOf(text, 10), Direction::LeftToRight);
        CHECK(store.bytes() <= 2 * most);
    };
    for (char16_t i = 0; i < 500; ++i) {
        get(u"in use");
        get(std::u16string(10, static_cast<char16_t>(0x4E00 + i)));
    }
    CHECK(shaper.shapings == 501);
    get(std::u16string(1000, u'x')); // larger than the store
    CHECK(store.bytes() > most / 2);
}
