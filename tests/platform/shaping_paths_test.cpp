#include "platform/qt_text_shaper.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <vector>

// Simple text is measured many clusters at a time. That must give what the slower way gives.

using namespace de;

namespace {

constexpr std::u16string_view pieces[] = {u"The quick ",
                                          u"brown fox",
                                          u"office ",
                                          u"ffi",
                                          u"AV",
                                          u"ATTo ",
                                          u" ",
                                          u"   ",
                                          u"e\u0301",
                                          u"x\u0301\u0323",
                                          u"\u0301",
                                          u" \u0302",
                                          u"\u0416\u0443\u043A ",
                                          u"\u03B1\u03B2 ",
                                          u"\u201Cq\u201D \u2014 ",
                                          u"12.5%",
                                          u"\t",
                                          u"\n",
                                          u"\uFFFC",
                                          u"\u00AD",
                                          u"f\u00ADi",
                                          u"\u200D",
                                          u"\u034F",
                                          u"\u2764",
                                          u"\U0001F469\u200D\U0001F467",
                                          u"\u05E9\u05DC ",
                                          u"\u0645\u0631 ",
                                          u"\u202B",
                                          u"\u202C",
                                          u"\u00A0",
                                          u"\u2003",
                                          u"\u6F22"};

// The last two, where a system has them, split the kerning of a pair between its two glyphs. The bundled
// fonts do not. The results must be equal in any font, so a system without them may take another one.
constexpr const char16_t* families[] = {u"Noto Sans", u"Noto Sans", u"Noto Serif", u"Times New Roman",
                                        u"Helvetica"};

} // namespace

TEST_CASE("text measured many clusters at a time has the result of measuring each cluster") {
    const auto fast = makeQtTextShaper();
    const auto slow = makeQtTextShaper(Measuring::EachCluster);
    std::mt19937 random(20261222); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    const auto below = [&](std::size_t limit) { return static_cast<std::size_t>(random() % limit); };
    for (int round = 0; round < 1500; ++round) {
        // Most rounds use the simple pieces at the front only, so that both ways are used.
        const std::size_t kinds = round % 3 == 0 ? std::size(pieces) : 16;
        std::u16string text;
        for (std::size_t count = below(60); count > 0; --count)
            text += pieces[below(kinds)];
        std::vector<StyledSpan> spans;
        const auto length = static_cast<std::uint32_t>(text.size());
        for (std::uint32_t at = 0; at < length || spans.empty();) {
            const auto end = at + 1 + static_cast<std::uint32_t>(below(200));
            StyledSpan span{at, end, {families[below(std::size(families))], fromPoints(8.5) + 12345}};
            span.font.italic = below(4) == 0;
            span.font.weight = below(4) == 0 ? 700 : 400;
            if (below(3) == 0)
                span.font.size *= 2;
            span.letterSpacing = below(4) == 0 ? 1000 : 0;
            spans.push_back(span);
            at = end;
        }
        const Direction base = below(4) == 0 ? Direction::RightToLeft : Direction::LeftToRight;
        const auto a = fast->shape(text, spans, base);
        const auto b = slow->shape(text, spans, base);
        INFO("round " << round);
        REQUIRE(std::ranges::equal(fast->clusters(*a), slow->clusters(*b)));
        REQUIRE(fast->line(*a, 0, length) == slow->line(*b, 0, length));
        const auto from = static_cast<std::uint32_t>(below(length + 1));
        REQUIRE(fast->line(*a, from, from + 40) == slow->line(*b, from, from + 40));
    }
}
