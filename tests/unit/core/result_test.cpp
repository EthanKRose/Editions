#include "core/base/result.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <utility>
#include <variant>

using de::Error;
using de::ErrorCode;
using de::Result;

TEST_CASE("a successful Result gives back its value") {
    const Result<int> result = 7;
    REQUIRE(result.ok());
    CHECK(static_cast<bool>(result));
    CHECK(result.value() == 7);
}

TEST_CASE("a failed Result gives back code, message and context") {
    const Result<int> result = Error{ErrorCode::InvalidArgument, "bad offset", "insert"};
    REQUIRE_FALSE(result.ok());
    CHECK_FALSE(static_cast<bool>(result));
    CHECK(result.error().code == ErrorCode::InvalidArgument);
    CHECK(result.error().message == "bad offset");
    CHECK(result.error().context == "insert");
}

TEST_CASE("a Result carries a move-only value in and out") {
    Result<std::unique_ptr<int>> result = std::make_unique<int>(3);
    REQUIRE(result.ok());
    CHECK(*result.value() == 3);

    Result<std::unique_ptr<int>> moved = std::move(result);
    REQUIRE(moved.ok());
    const std::unique_ptr<int> taken = std::move(moved).value();
    CHECK(*taken == 3);
}

TEST_CASE("a Result<void> is a success by default or holds an error") {
    const Result<void> good;
    CHECK(good.ok());
    const Result<void> bad = Error{ErrorCode::InvalidArgument, "no", ""};
    REQUIRE_FALSE(bad.ok());
    CHECK(bad.error().message == "no");
}

#ifdef NDEBUG // debug builds assert instead: result_wrong_side.cpp
TEST_CASE("without assertions, reading the wrong side of a Result throws") {
    Result<int> failed = Error{ErrorCode::InvalidArgument, "expected", ""};
    CHECK_THROWS_AS(failed.value(), std::bad_variant_access);
    CHECK_THROWS_AS(std::as_const(failed).value(), std::bad_variant_access);
    CHECK_THROWS_AS(std::move(failed).value(), std::bad_variant_access);
    CHECK_THROWS_AS(Result<int>(7).error(), std::bad_variant_access);
    CHECK_THROWS_AS(Result<void>().error(), std::bad_variant_access);
}
#endif
