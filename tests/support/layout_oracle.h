#pragma once

#include "layout/page_builder.h"
#include "support/fake_shaper.h"
#include "support/page_numbers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace de::test {

// After each change, pages made from those of an earlier version are those that layout from nothing gives.
class Oracle {
public:
    explicit Oracle(std::uint32_t seed) : random_(seed) {}

    // Lays out the next version from each state that is left from the ones before.
    void check(const Document& document) {
        const DerivedData derived = nextDerivedData(document, complete_);
        const LayoutState full = layoutAll(document, derived, shaper_);
        std::size_t size = full.leaves->all.size() + full.pages.size();
        for (const Ref<PageLayout>& page : full.pages) {
            size += page->cells.size() + page->lines.size();
            for (const PlacedFragment& item : page->items)
                size += item.fragment->lines.size();
        }
        work += size * (3 + parts_.size());
        for (const LayoutState& part : parts_) // the second edit comes before the job for the first one ends
            finish(part, document, derived, full);

        // Every 16th time, the job is given up behind each page, or each nth one of a long document, else
        // after a random step.
        constexpr std::size_t most = 32;
        const bool isThorough = random_() % 16 == 0;
        const std::size_t nth = full.pages.size() / most + 1, first = random_() % nth;
        const std::size_t stop = random_() % (full.leaves->all.size() + 1);
        std::vector<LayoutState> parts;
        LayoutJob job(complete_, document, derived, cache_);
        for (std::size_t steps = 0;; ++steps) {
            const std::size_t count = job.state().pages.size();
            if (steps == stop || (isThorough && count % nth == first &&
                                  (parts.empty() || parts.back().pages.size() != count))) {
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
        // And until the page numbers are right.
        LayoutPasses passes(job.state(), cache_);
        while (passes.step()) {
        }
        complete_ = passes.state();
        if (passes.count() > 1) {
            work += size * passes.count();
            ++corrected;
            isRight = isRight && complete_ == layoutAll(document, complete_.derived, shaper_);
        }
        if (isRight)
            wrong = wrongNumber(complete_);
        isRight = isRight && passes.count() <= LayoutPasses::most && wrong.empty();
        parts_ = std::move(parts);
    }

    const LayoutState& state() const { return complete_; } // of the last version

    bool isRight = true;
    std::string wrong;         // a page number that is
    std::size_t work = 0;      // about how much was laid out, in lines, cells and borders
    std::size_t corrected = 0; // versions whose numbers took another pass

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

} // namespace de::test
