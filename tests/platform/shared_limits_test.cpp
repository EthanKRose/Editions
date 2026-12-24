#include "io/base/limits.h"
#include "platform/image_decoder.h"

#include <catch2/catch_test_macros.hpp>

// src/io may not include src/platform, so the size of a picture is written down in both.
TEST_CASE("a picture that may be opened from a file may be in a document, and the other way round") {
    CHECK(de::Limits{}.mediaPart == de::mostImageBytes);
}
