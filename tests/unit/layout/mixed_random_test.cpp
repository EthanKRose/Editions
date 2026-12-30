#include "layout/page_builder.h"

#include "property/generator.h"
#include "support/floats.h"
#include "support/layout_oracle.h"
#include "support/mixed.h"
#include "support/notes.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Random documents that have columns, footnotes, merged cells, headers and pictures all at once.

using namespace de;
using namespace de::test;

namespace {

// What is wrong with the text of the body, or nothing: each paragraph has all of its lines, once and in their
// order, also in cells. Of the pages one after the other no two are empty.
std::string problemOf(const LayoutState& state, FlowCache& cache) {
    std::map<BlockId, std::uint32_t> ends;
    bool wasBlank = false;
    for (const Ref<PageLayout>& page : state.pages) {
        if (std::exchange(wasBlank, page->isBlank()) && wasBlank)
            return "two pages are empty";
        for (const PlacedFragment& item : page->items) {
            if (item.region != RegionKind::Body || item.isRepeated || !item.fragment->content)
                continue;
            for (const PlacedLine& line : item.fragment->lines) {
                const auto [end, isNew] = ends.try_emplace(item.fragment->block, 0);
                if (line.line->begin != end->second)
                    return "a line is not behind the one before it";
                end->second = line.line->end;
            }
        }
    }
    for (const Leaf& leaf : state.leaves->all) {
        if (!leaf.paragraph)
            continue;
        const auto end = ends.find(leaf.id());
        const std::size_t length = cache.content(state.document, state.derived, leaf)->text.size();
        if (end == ends.end() ? !leaf.place.table && !cache.isHidden(state.document, state.derived, leaf)
                              : end->second != length)
            return "a paragraph has no end";
    }
    return "";
}

// How many pages have these things at once.
struct Counts {
    std::size_t pages = 0, columns = 0, noted = 0, floating = 0, merged = 0, all = 0;

    void add(const LayoutState& state) {
        for (const Ref<PageLayout>& page : state.pages) {
            const bool hasColumns = std::ranges::any_of(page->columns, [&](const BodyColumn& each) {
                return &each != page->columns.data() && each.band == (&each - 1)->band;
            });
            const bool hasNotes = !page->notes.empty();
            const bool hasFloats = std::ranges::any_of(
                page->floats, [](const PlacedFloat& each) { return each.region == RegionKind::Body; });
            const bool hasMerged = std::ranges::any_of(page->cells, [](const CellBox& each) {
                return each.region == RegionKind::Body && each.rows > 1;
            });
            ++pages;
            columns += hasColumns ? 1U : 0U;
            noted += hasNotes ? 1U : 0U;
            floating += hasFloats ? 1U : 0U;
            merged += hasMerged ? 1U : 0U;
            all += hasColumns && hasNotes && (hasFloats || hasMerged) ? 1U : 0U;
        }
    }
};

} // namespace

TEMPLATE_TEST_CASE_SIG("documents that mix all kinds of layout keep the rules of each through all edits", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    const property::SeedRange seeds = property::chosenSeeds({1, 96});
    FakeShaper shaper;
    FlowCache cache(shaper);
    Counts counts;
    for (std::uint64_t seed = std::uint64_t{seeds.first} + part; seed <= seeds.second; seed += 8) {
        INFO("seed " << seed);
        std::mt19937 random(static_cast<std::uint32_t>(seed));
        Oracle oracle(static_cast<std::uint32_t>(seed));
        Document document = mixedDocument(static_cast<std::uint32_t>(seed), random);
        for (int change = 0; change < 12; ++change) {
            INFO("change " << change);
            oracle.check(document);
            INFO(oracle.wrong);
            REQUIRE(oracle.isRight);
            REQUIRE(problemOf(oracle.state(), cache) == "");
            REQUIRE(FloatsCheck(oracle.state()).problem() == "");
            REQUIRE(NotesCheck(oracle.state()).problem() == "");
            counts.add(oracle.state());
            document = withMixedChange(document, random);
        }
    }
    CAPTURE(counts.pages, counts.columns, counts.noted, counts.floating, counts.merged, counts.all);
    CHECK(counts.all > 50);
}
