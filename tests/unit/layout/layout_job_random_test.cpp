#include "layout/page_builder.h"

#include "property/generator.h"
#include "property/start_document.h"
#include "support/fake_shaper.h"
#include "support/pages.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <vector>

// The oracle: after each random edit, undo and redo, pages made from those of an earlier version are those
// that layout from nothing gives. The commands and their choices come from tests/property.

using namespace de;
using namespace de::test;

namespace {

class Oracle {
public:
    explicit Oracle(std::uint32_t seed) : random_(seed) {}

    // Lays out the next version from each state that is left from the ones before.
    void check(const Document& document) {
        const DerivedData derived = computeDerivedData(document, complete_.derived);
        const LayoutState full = layoutAll(document, derived, shaper_);
        for (const LayoutState& part : parts_) // the second edit comes before the job for the first one ends
            finish(part, document, derived, full);

        // Every 16th time, the job is given up after each step, else after a random one.
        const bool isThorough = random_() % 16 == 0;
        const std::size_t stop = random_() % (full.leaves->all.size() + 1);
        std::vector<LayoutState> parts;
        LayoutJob job(complete_, document, derived, cache_);
        for (std::size_t steps = 0;; ++steps) {
            const std::size_t count = job.state().pages.size();
            if (steps == stop || (isThorough && (parts.empty() || parts.back().pages.size() != count))) {
                isRight = isRight && count <= full.pages.size() &&
                          std::equal(job.state().pages.begin(), job.state().pages.end(), full.pages.begin(),
                                     isEqual<PageLayout>);
                parts.push_back(job.state()); // the same after all steps between two pages
            }
            if (!job.step())
                break;
        }
        isRight =
            isRight && job.state().isComplete() && job.state() == full && job.state().reach == full.reach;
        for (const Ref<PageLayout>& page : job.state().pages)
            reused += std::ranges::find(complete_.pages, page) != complete_.pages.end() ? 1U : 0U;
        pages += full.pages.size();
        complete_ = job.state();
        parts_ = std::move(parts);
    }

    bool isRight = true;
    std::size_t pages = 0, reused = 0;

private:
    void finish(const LayoutState& base, const Document& document, const DerivedData& derived,
                const LayoutState& full) {
        LayoutJob job(base, document, derived, cache_);
        while (job.step()) {
        }
        isRight = isRight && job.state() == full && job.state().reach == full.reach;
    }

    std::mt19937 random_;
    FakeShaper shaper_;
    FlowCache cache_{shaper_};
    LayoutState complete_;
    std::vector<LayoutState> parts_;
};

} // namespace

// DE_PROPERTY_SEEDS works here as in tests/property/undo_test.cpp.
TEMPLATE_TEST_CASE_SIG("incremental layout equals full layout after random edits", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3) {
    constexpr std::uint32_t parts = 4;
    const property::SeedRange seeds = property::chosenSeeds({1, 48});
    std::size_t pages = 0, reused = 0;
    for (std::uint64_t next = std::uint64_t{seeds.first} + part; next <= seeds.second; next += parts) {
        const auto seed = static_cast<std::uint32_t>(next);
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const Document start = withLayout(property::startDocument(seed), random);
        property::RandomEdits edits(seed);
        Editor editor(start, edits.clock(), edits.wallClock());
        Oracle oracle(seed);
        oracle.check(start);
        std::size_t changes = 0;
        std::optional<std::size_t> wrong;
        const Subscription observer = editor.onChange([&](const Change& change) {
            ++changes;
            if (oracle.isRight)
                oracle.check(change.after);
            if (!oracle.isRight && !wrong)
                wrong = changes;
        });
        if (const auto failure = edits.run(editor, 60)) {
            std::cerr << failure->report;
            FAIL("the edits themselves failed, see above");
        }
        INFO("wrong after change " << wrong.value_or(0));
        REQUIRE_FALSE(wrong);
        pages += oracle.pages;
        reused += oracle.reused;
    }
    INFO(pages << " pages, " << reused << " reused");
    CHECK(reused * 2 > pages); // the documents are small, and many edits reach far
}
