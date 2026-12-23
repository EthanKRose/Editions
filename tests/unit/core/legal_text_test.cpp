#include "core/text/legal_text.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstdio>
#include <random>
#include <string>

using de::legalText;

TEST_CASE("control characters become U+FFFD") {
    CHECK(legalText(u"a\u000Bb\u000Cc") == u"a\uFFFDb\uFFFDc");
    CHECK(legalText(u"a\rb") == u"a\uFFFDb");
    CHECK(legalText(std::u16string(1, u'\0')) == u"\uFFFD");
    CHECK(legalText(u"\u001F \u007F") == u"\uFFFD \u007F");
}

TEST_CASE("tab and newline are kept") { CHECK(legalText(u"tab\tline\n") == u"tab\tline\n"); }

TEST_CASE("unpaired surrogates become U+FFFD and pairs stay") {
    CHECK(legalText(std::u16string{u'x', char16_t(0xD83D)}) == u"x\uFFFD");
    CHECK(legalText(std::u16string{char16_t(0xDC00), u'x'}) == u"\uFFFDx");
    CHECK(legalText(std::u16string{char16_t(0xDC00), char16_t(0xD83D)}) == u"\uFFFD\uFFFD");
    CHECK(legalText(std::u16string{char16_t(0xD83D), char16_t(0xD83D), char16_t(0xDC69)}) ==
          u"\uFFFD\U0001F469");
    CHECK(legalText(u"\U0001F469\U0010FFFF") == u"\U0001F469\U0010FFFF");
}

TEST_CASE("the object character and the XML noncharacters become U+FFFD") {
    CHECK(legalText(u"\uFFFC\uFFFE\uFFFF") == u"\uFFFD\uFFFD\uFFFD");
}

TEST_CASE("legal text has the same length and is unchanged by a second pass") {
    constexpr std::uint32_t seed = 20261221;
    std::mt19937 random(seed); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    constexpr char16_t units[] = {u'a',   u' ',   u'\t',  u'\n',  u'\r',  0x0001, 0xD83D,
                                  0xDC69, 0xFFFC, 0xFFFD, 0xFFFE, 0xFFFF, 0x00E9};
    for (int round = 0; round < 2000; ++round) {
        std::u16string text(random() % 12, u'a');
        for (char16_t& unit : text)
            unit = units[random() % std::size(units)];
        INFO("seed " << seed << ", round " << round);
        const std::u16string once = legalText(text);
        REQUIRE(once.size() == text.size());
        REQUIRE(legalText(once) == once);
    }
}
