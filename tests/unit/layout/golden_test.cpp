#include "support/golden.h"

#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace de;
using namespace de::test;

TEST_CASE("golden files write lengths in points and tell every Emu apart") {
    CHECK(golden::points(0) == "0");
    CHECK(golden::points(fromPoints(12.5)) == "12.5");
    CHECK(golden::points(-emuPerPoint) == "-1");
    CHECK(golden::points(1) == "0.00008");
    CHECK(golden::points(2) == "0.00016");
    CHECK(golden::points(-emuPerPoint + 1) == "-0.99992");
    CHECK(golden::points(std::numeric_limits<Emu>::min()).front() == '-');
    CHECK(golden::quoted(u"a\"\\\t\n\u00AD\u05D0") == "\"a\\\"\\\\\\t\\n\\u00AD\xD7\x90\"");
}

TEST_CASE("golden files compare numbers within a tolerance, and strings and line ends as they should") {
    const Emu quarter = emuPerPoint / 4;
    CHECK(golden::difference("{\"x\": 1.5}\n", "{\"x\": 1.5}\r\n", 0).empty());
    CHECK(golden::difference("{\"x\": 1.5}\r\n", "{\"x\": 1.5}\n", 0).empty());
    CHECK(golden::difference("[1, 2]", "[1, 2.00008]", 0) == "row 1: 2.00008 instead of 2");
    CHECK(golden::difference("[1, 2]", "[1.25, 1.75]", quarter).empty());
    CHECK_FALSE(golden::difference("[1, 2]", "[1, 2.251]", quarter).empty());
    CHECK_FALSE(golden::difference("\"3-4\"", "\"3-5\"", emuPerPoint * 10).empty());
    CHECK_FALSE(golden::difference("[1]", "[1]]", quarter).empty());
    CHECK(golden::difference("a\nb", "a\nc", 0) == "row 2: c instead of b");
}
