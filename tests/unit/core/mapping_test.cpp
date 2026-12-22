#include "core/edit/mapping.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using namespace de;

namespace {

constexpr BlockId a{1}, b{2}, c{3};

// Checks where one position goes, under both gravities, and whether it counts as deleted.
void check(const Mapping& mapping, Position from, Position before, Position after, bool deleted = false) {
    INFO("block " << from.block.value << ", offset " << from.offset);
    CHECK(mapping.map(from, Gravity::Before) == Mapped{before, deleted});
    CHECK(mapping.map(from, Gravity::After) == Mapped{after, deleted});
}
void check(const Mapping& mapping, Position from, Position to) { check(mapping, from, to, to); }

} // namespace

TEST_CASE("an empty mapping changes no position") {
    check({}, {a, 5}, {a, 5});
    check(Mapping().inverted(), {a, 5}, {a, 5});
}

TEST_CASE("a replaced range keeps its edges and collapses what is inside by gravity") {
    const Mapping mapping = Mapping::replaced(a, 2, 3, 5); // [2, 5) became [2, 7)
    check(mapping, {a, 1}, {a, 1});
    check(mapping, {a, 2}, {a, 2});
    check(mapping, {a, 3}, {a, 2}, {a, 7}, true);
    check(mapping, {a, 4}, {a, 2}, {a, 7}, true);
    check(mapping, {a, 5}, {a, 7});
    check(mapping, {a, 6}, {a, 8});
    check(mapping, {b, 3}, {b, 3});
}

TEST_CASE("a deletion maps both edges to the same place, not deleted") {
    const Mapping mapping = Mapping::replaced(a, 2, 3, 0);
    check(mapping, {a, 2}, {a, 2});
    check(mapping, {a, 3}, {a, 2}, {a, 2}, true);
    check(mapping, {a, 5}, {a, 2});
    check(mapping, {a, 6}, {a, 3});
}

TEST_CASE("at a pure insertion gravity decides") {
    const Mapping mapping = Mapping::replaced(a, 2, 0, 4);
    check(mapping, {a, 1}, {a, 1});
    check(mapping, {a, 2}, {a, 2}, {a, 6});
    check(mapping, {a, 3}, {a, 7});
}

TEST_CASE("a split moves what is after the offset, and at the offset gravity decides") {
    const Mapping mapping = Mapping::split(a, 3, b);
    check(mapping, {a, 2}, {a, 2});
    check(mapping, {a, 3}, {a, 3}, {b, 0});
    check(mapping, {a, 5}, {b, 2});
    check(mapping, {c, 5}, {c, 5});
}

TEST_CASE("a join moves the second paragraph behind the first") {
    const Mapping mapping = Mapping::joined(a, 3, b);
    check(mapping, {a, 0}, {a, 0});
    check(mapping, {a, 3}, {a, 3});
    check(mapping, {b, 0}, {a, 3});
    check(mapping, {b, 2}, {a, 5});
    check(mapping, {c, 2}, {c, 2});
}

TEST_CASE("an inverted mapping swaps the roles") {
    const Mapping insertion = Mapping::replaced(a, 2, 3, 0).inverted();
    check(insertion, {a, 2}, {a, 2}, {a, 5});
    check(insertion, {a, 3}, {a, 6});
    const Mapping replacement = Mapping::replaced(a, 2, 1, 2).inverted();
    check(replacement, {a, 3}, {a, 2}, {a, 3}, true);
    check(replacement, {a, 4}, {a, 3});

    const Mapping join = Mapping::split(a, 3, b).inverted();
    check(join, {b, 2}, {a, 5});
    check(join, {a, 3}, {a, 3});
    const Mapping split = Mapping::joined(a, 3, b).inverted();
    check(split, {a, 3}, {a, 3}, {b, 0});
    check(split, {a, 4}, {b, 1});
}

TEST_CASE("appended mappings apply in order, and inverted ones in the opposite order") {
    Mapping mapping = Mapping::replaced(a, 0, 0, 2);
    mapping.append(Mapping::split(a, 4, b));
    mapping.append(Mapping::replaced(b, 1, 2, 0));
    check(mapping, {a, 1}, {a, 3});
    check(mapping, {a, 2}, {a, 4}, {b, 0});
    check(mapping, {a, 3}, {b, 1});
    check(mapping, {a, 4}, {b, 1}, {b, 1}, true); // stays marked by an earlier or later part
    check(mapping, {a, 6}, {b, 2});

    const Mapping back = mapping.inverted();
    check(back, {a, 3}, {a, 1});
    check(back, {b, 2}, {a, 6});
    check(back, {a, 1}, {a, 0}, {a, 0}, true);
}

TEST_CASE("a position deleted by an early change stays deleted through later ones") {
    Mapping mapping = Mapping::replaced(a, 2, 2, 0);
    mapping.append(Mapping::replaced(a, 0, 0, 1));
    check(mapping, {a, 3}, {a, 3}, {a, 3}, true);
}

TEST_CASE("a mapping can be appended to itself") {
    Mapping mapping = Mapping::replaced(a, 0, 0, 1);
    mapping.append(mapping);
    check(mapping, {a, 4}, {a, 6});
}
