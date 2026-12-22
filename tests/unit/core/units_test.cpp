#include "core/base/units.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("docx lengths convert exactly") {
    CHECK(de::fromPoints(1) == 12700);
    CHECK(de::fromTwips(1) == 635);
    CHECK(de::fromTwips(-1440) == -914400); // one inch, negative indent
    CHECK(de::toPoints(de::fromPoints(10.5)) == 10.5);
}

TEST_CASE("points round to the nearest EMU on both sides of zero") {
    STATIC_CHECK(de::fromPoints(0.4 / 12700) == 0);
    STATIC_CHECK(de::fromPoints(0.6 / 12700) == 1);
    STATIC_CHECK(de::fromPoints(-0.4 / 12700) == 0);
    STATIC_CHECK(de::fromPoints(-0.6 / 12700) == -1);
    STATIC_CHECK(de::fromPoints(-10.5) == -133350);
    STATIC_CHECK(de::fromPoints(0.125) == 1588); // exactly 1587.5 EMU: halves go away from zero
    STATIC_CHECK(de::fromPoints(-0.125) == -1588);
}
