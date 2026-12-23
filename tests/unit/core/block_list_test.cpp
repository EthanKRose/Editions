#include "core/model/block_list.h"

#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <random>
#include <set>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

static_assert(std::forward_iterator<BlockList::Iterator>);

Block numbered(std::uint64_t id) {
    Paragraph paragraph = p();
    paragraph.id = {id};
    return block(paragraph);
}

// Paragraphs with the IDs first, first + 1, ...
std::vector<Block> paragraphs(std::uint64_t first, std::size_t count) {
    std::vector<Block> result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        result.push_back(numbered(first + i));
    return result;
}

std::set<const void*> chunkPointers(const BlockList& list) {
    std::set<const void*> result;
    for (const auto& chunk : list.chunks())
        result.insert(chunk.get());
    return result;
}

std::size_t newChunks(const BlockList& before, const BlockList& after) {
    const std::set<const void*> old = chunkPointers(before);
    return static_cast<std::size_t>(
        std::ranges::count_if(after.chunks(), [&](const auto& chunk) { return !old.contains(chunk.get()); }));
}

// The list holds exactly these nodes, and its chunks obey their rule.
void check(const BlockList& list, const std::vector<Block>& expected) {
    REQUIRE(list.size() == expected.size());
    REQUIRE(list.empty() == expected.empty());
    REQUIRE(std::equal(list.begin(), list.end(), expected.begin(), expected.end(), sameNode));
    std::size_t previous = BlockList::maxChunk;
    for (const auto& chunk : list.chunks()) {
        REQUIRE(!chunk->empty());
        REQUIRE(chunk->size() <= BlockList::maxChunk);
        REQUIRE(previous + chunk->size() > BlockList::maxChunk);
        previous = chunk->size();
        for (const BlockList::Entry& entry : *chunk)
            REQUIRE(entry.id == blockId(entry.block));
    }
}

} // namespace

TEST_CASE("an empty block list") {
    check(BlockList(), {});
    check(BlockList(std::vector<Block>{}), {});
    CHECK(BlockList().begin() == BlockList().end());
    CHECK(BlockList().find({1}) == nullptr);
    check(BlockList().insert(0, paragraphs(1, 1)).erase(0), {});
}

TEST_CASE("a block list keeps the order and finds blocks by index and ID") {
    for (const std::size_t count : {1U, 127U, 128U, 129U, 256U, 257U, 1000U}) {
        INFO(count);
        const std::vector<Block> all = paragraphs(1, count);
        const BlockList list(all);
        check(list, all);
        CHECK(sameNode(list.front(), all.front()));
        CHECK(sameNode(list.back(), all.back()));
        for (std::size_t i = 0; i < count; ++i) {
            REQUIRE(sameNode(list.at(i), all[i]));
            REQUIRE(list.indexOf({i + 1}) == i);
            REQUIRE(list.find({i + 1}) != nullptr);
            REQUIRE(sameNode(*list.find({i + 1}), all[i]));
        }
        CHECK(list.find({count + 1}) == nullptr);
        CHECK(list.indexOf({count + 1}) == count);
    }
}

TEST_CASE("replacing one of 10,000 blocks leaves every other chunk pointer unchanged") {
    std::vector<Block> all = paragraphs(1, 10000);
    const BlockList list(all);
    for (const std::size_t index : {0U, 125U, 126U, 127U, 128U, 5000U, 9999U}) {
        INFO(index);
        const Block added = numbered(20000);
        const BlockList changed = list.replace(index, added);
        REQUIRE(changed.chunks().size() == list.chunks().size());
        CHECK(newChunks(list, changed) == 1);
        std::vector<Block> expected = all;
        expected[index] = added;
        check(changed, expected);
    }
    check(list, all); // the original never changes
}

TEST_CASE("inserting and erasing at chunk edges keeps the order and the size limit") {
    std::vector<Block> all = paragraphs(1, 1280);
    const BlockList list(all);
    for (const std::size_t index : {0U, 1U, 127U, 128U, 129U, 256U, 1279U, 1280U}) {
        for (const std::size_t count : {1U, 2U, 127U, 128U, 129U, 300U}) {
            INFO(index << " " << count);
            const std::vector<Block> added = paragraphs(5000, count);
            std::vector<Block> expected = all;
            expected.insert(expected.begin() + static_cast<std::ptrdiff_t>(index), added.begin(),
                            added.end());
            const BlockList longer = list.insert(index, added);
            check(longer, expected);
            CHECK(newChunks(list, longer) <= count / BlockList::maxChunk + 3);
            const BlockList restored = longer.erase(index, count);
            check(restored, all);
            CHECK(newChunks(longer, restored) <= 2);
        }
    }
}

TEST_CASE("erasing a single block copies at most two chunks") {
    const BlockList list(paragraphs(1, 1280));
    for (std::size_t index = 0; index < 1280; ++index)
        REQUIRE(newChunks(list, list.erase(index)) <= 2);
}

TEST_CASE("many erasures leave no trail of tiny chunks") {
    std::vector<Block> all = paragraphs(1, 10000);
    BlockList list(all);
    // Keep every 50th block: without merging, 79 chunks of 2 or 3 blocks would remain.
    for (std::size_t i = all.size(); i-- > 0;) {
        if (i % 50 != 0) {
            all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
            list = list.erase(i);
        }
    }
    check(list, all);
    CHECK(list.chunks().size() <= 3);
}

TEST_CASE("random changes match a plain vector") {
    constexpr std::uint32_t seed = 20261221;
    std::mt19937 random(seed);      // NOLINT(bugprone-random-generator-seed): tests are deterministic
    const auto amount = [&random] { // mostly 0 to 2, sometimes more than two chunks
        const bool large = random() % 4 == 0;
        return static_cast<std::size_t>(random() % (large ? 300U : 3U));
    };
    for (int round = 0; round < 20; ++round) {
        std::vector<Block> expected = paragraphs(1, random() % 600);
        BlockList list(expected);
        std::uint64_t nextId = 1000;
        for (int change = 0; change < 60; ++change) {
            INFO("seed " << seed << ", round " << round << ", change " << change);
            const std::size_t index = random() % (expected.size() + 1);
            const std::size_t count = std::min(amount(), expected.size() - index);
            const std::vector<Block> added = paragraphs(nextId, amount());
            nextId += added.size();
            const auto at = expected.begin() + static_cast<std::ptrdiff_t>(index);
            expected.insert(expected.erase(at, at + static_cast<std::ptrdiff_t>(count)), added.begin(),
                            added.end());
            list = list.splice(index, count, added);
            check(list, expected);
        }
    }
}

TEST_CASE("a null block has no ID and does no harm") {
    const Block missing = Ref<Table>();
    CHECK(blockId(missing) == BlockId{});
    CHECK(sameNode(missing, missing));
    CHECK_FALSE(sameNode(missing, Ref<Paragraph>()));
    check(BlockList(std::vector<Block>{missing}), {missing});
}
