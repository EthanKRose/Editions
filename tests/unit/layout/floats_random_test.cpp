#include "layout/page_builder.h"

#include "property/generator.h"
#include "property/start_document.h"
#include "support/columns.h"
#include "support/floats.h"
#include "support/layout_oracle.h"
#include "support/mixed.h"
#include "support/notes.h"
#include "support/pages.h"
#include "support/random_tables.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>

// Random documents with pictures beside the text, together with columns, notes, tables and headers.

using namespace de;
using namespace de::test;

namespace {

Document startOf(std::uint32_t seed, std::mt19937& random) {
    Document result = withLayout(seed % 3 == 0 ? doc(p(u"end")) : property::startDocument(seed), random);
    if (seed % 3 == 0)
        result = withMergedTables(result, random);
    result = onWidePages(result, random);
    if (seed % 2 == 0)
        result = withRandomColumns(result, random);
    if (seed % 5 > 2)
        result = withRandomHeaders(result, random);
    if (seed % 4 > 1)
        result = withRandomNotes(result, random);
    return withRandomFloats(result, 2, random);
}

} // namespace

TEMPLATE_TEST_CASE_SIG("incremental layout equals full layout after random changes of floats", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15) {
    const property::SeedRange seeds = property::chosenSeeds({1, 96});
    std::size_t all = 0, moved = 0;
    for (std::uint64_t seed = std::uint64_t{seeds.first} + part; seed <= seeds.second; seed += 16) {
        INFO("seed " << seed);
        std::mt19937 random(static_cast<std::uint32_t>(seed));
        Oracle oracle(static_cast<std::uint32_t>(seed));
        Document document = startOf(static_cast<std::uint32_t>(seed), random);
        for (int change = 0; change < 16; ++change) {
            INFO("change " << change);
            oracle.check(document);
            INFO(oracle.wrong);
            REQUIRE(oracle.isRight);
            FloatsCheck floats(oracle.state());
            REQUIRE(floats.problem() == "");
            REQUIRE(NotesCheck(oracle.state()).problem() == "");
            all += floats.all;
            moved += floats.count;
            document = withMixedChange(document, random);
        }
    }
    CAPTURE(all, moved);
    CHECK(all > 100);
    CHECK(moved > 2);
}
