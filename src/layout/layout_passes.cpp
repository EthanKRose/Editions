#include "layout/layout_passes.h"

#include "layout/page_numbers.h"

#include <utility>

namespace de {

LayoutPasses::LayoutPasses(LayoutState first, FlowCache& cache) : cache_(cache), state_(std::move(first)) {
    look();
}

void LayoutPasses::look() {
    next_.reset();
    const auto& old = state_.derived.pageValues;
    auto values = pageValuesOf(state_, cache_);
    if (values == old || isCorrected_)
        return;
    next_ = state_.derived;
    for (auto& [place, extra] : next_->extraWidths)
        if (const DerivedData::PageValues::const_iterator before = old.find(place), now = values.find(place);
            before == old.end() || now == values.end() || before->second != now->second)
            extra = 0;
    next_->pageValues = std::move(values);
    const bool isLast = count_ == most;
    if (count_ + 1 >= 3)
        keepWidths(state_, *next_, cache_, isLast);
    if (isLast)
        isCorrected_ = true;
    else
        ++count_;
}

bool LayoutPasses::step() {
    if (!next_)
        return false;
    if (!job_)
        job_ = std::make_unique<LayoutJob>(state_, state_.document, *next_, cache_);
    if (job_->step())
        return true;
    state_ = job_->state();
    job_.reset();
    look();
    return !isDone();
}

} // namespace de
