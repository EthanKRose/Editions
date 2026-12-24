#include "io/base/loss_report.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>

using de::LossCode;
using de::LossReport;
using de::LossSeverity;

namespace {

std::u16string numbered(std::size_t number) {
    const std::string digits = std::to_string(number);
    return {digits.begin(), digits.end()};
}

} // namespace

TEST_CASE("only what is lost is a loss") {
    LossReport report;
    CHECK_FALSE(report.hasLoss());
    report.add(LossSeverity::Preserved, LossCode::UnknownElement, u"w:object");
    report.add(LossSeverity::Approximated, LossCode::UnknownElement, u"w:object");
    CHECK_FALSE(report.hasLoss());
    report.add(LossSeverity::Lost, LossCode::UnknownElement, u"w:object");
    CHECK(report.hasLoss());
    CHECK(report.items.size() == 3);
}

TEST_CASE("equal things are counted together, at the place of the first") {
    LossReport report;
    const de::Position first{de::BlockId{7}, 3};
    report.add(LossSeverity::Lost, LossCode::UnknownElement, u"a", first);
    report.add(LossSeverity::Lost, LossCode::UnknownElement, u"b");
    report.add(LossSeverity::Lost, LossCode::UnknownElement, u"a", de::Position{de::BlockId{9}, 1});
    REQUIRE(report.items.size() == 2);
    CHECK(report.items[0] == de::LossItem{LossSeverity::Lost, LossCode::UnknownElement, u"a", 2, first});
    CHECK(report.items[1].count == 1);
}

TEST_CASE("a file cannot make a report endless, and a loss still shows") {
    LossReport report;
    for (std::size_t i = 0; i < LossReport::mostItems + 50; ++i)
        report.add(LossSeverity::Preserved, LossCode::UnknownElement, numbered(i));
    report.add(LossSeverity::Lost, LossCode::UnknownElement, u"the one that matters");
    CHECK(report.hasLoss());
    REQUIRE(report.items.size() == LossReport::mostItems + 2);
    CHECK(report.items[LossReport::mostItems].code == LossCode::More);
    CHECK(report.items[LossReport::mostItems].count == 50);

    LossReport longName;
    longName.add(LossSeverity::Lost, LossCode::UnknownElement,
                 std::u16string(LossReport::longestDetail - 1, u'x') + u"\U0001F469 and more");
    CHECK(longName.items.at(0).detail == std::u16string(LossReport::longestDetail - 1, u'x')); // no half pair
}
