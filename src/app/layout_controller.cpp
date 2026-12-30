#include "app/layout_controller.h"

#include "app/selection_ends.h"
#include "core/commands/notes.h"
#include "layout/derived_data.h"
#include "layout/geometry.h"
#include "layout/layout_passes.h"
#include "layout/page_numbers.h"
#include "platform/qt_text_shaper.h"

#include <QCursor>
#include <QGuiApplication>
#include <QScopeGuard>

#include <algorithm>
#include <utility>

namespace de {

namespace {

// The first leaf that is another paragraph than before, or 0 if all are the same.
std::size_t firstEdited(const LayoutState& before, const LayoutState& after) {
    const std::vector<Leaf>&old = before.leaves->all, &now = after.leaves->all;
    const auto isSame = [](const Leaf& a, const Leaf& b) {
        return a.paragraph && b.paragraph ? *a.paragraph == *b.paragraph : a.opaque == b.opaque;
    };
    const auto first = std::ranges::mismatch(old, now, isSame).in2;
    return first == now.end() ? 0 : static_cast<std::size_t>(first - now.begin());
}

// Whether the pages that there are have all of the leaf's own text. The cell that it is in can go on: rows
// that are merged with it over many pages are not worth waiting for.
bool hasTextOf(const LayoutState& state, std::size_t leaf) {
    if (state.hasAllOf(leaf))
        return true;
    // First whether they come so far, as this is asked for each row and the geometry looks for the paragraph.
    const Leaf& found = state.leaves->all[leaf];
    if (!found.paragraph || state.reach.empty() || state.reach.back().end < state.leaves->unitOf(leaf))
        return false;
    const auto length = static_cast<std::uint32_t>((*found.paragraph)->text.size());
    return Geometry(state).caretRect({{found.id(), length}, Affinity::After}).has_value();
}

struct Start {
    std::unique_ptr<LayoutJob> job;
    std::size_t changed = 0; // the first leaf that differs from the newest state
};

// The job for a version of the document. Pages come from the last complete state, or if that has none at the
// front, from the newest one. Only a complete state has pages for behind the change (SPEC 7.9).
Start startJob(const LayoutState& complete, const LayoutState& newest, const Document& document,
               const DerivedData& derived, FlowCache& cache) {
    Start result;
    result.job = std::make_unique<LayoutJob>(newest, document, derived, cache);
    result.changed = result.job->firstChange();
    if (newest.isComplete())
        return result;
    auto other = std::make_unique<LayoutJob>(complete, document, derived, cache);
    if (!other->state().pages.empty() || result.job->state().pages.empty())
        result.job = std::move(other);
    return result;
}

} // namespace

LayoutTools::LayoutTools()
    : makeShaper([] { return makeQtTextShaper(); }), clock([] { return std::chrono::steady_clock::now(); }),
      workerDelay(50) {}

LayoutController::LayoutController(QObject* parent, LayoutTools tools)
    : QObject(parent), tools_(std::move(tools)), shaper_(tools_.makeShaper()),
      lines_(std::make_shared<LineStore>()), cache_(*shaper_, lines_) {
    delay_.setSingleShot(true);
    delay_.setInterval(tools_.workerDelay);
    connect(&delay_, &QTimer::timeout, this, &LayoutController::startWorker);
    connect(this, &LayoutController::workerFinished, this, &LayoutController::takeResult,
            Qt::QueuedConnection);
    worker_ = std::jthread([this](const std::stop_token& stop) { work(stop); });
}

LayoutController::~LayoutController() = default;

// By value, because it may be the one of state_.
// NOLINTNEXTLINE(performance-unnecessary-value-param)
void LayoutController::setDocument(Document document) {
    complete_ = state_ = {};
    job_.reset();
    layOut(document, true);
}

void LayoutController::layOut(const Document& document, bool isAnother) try {
    ++generation_; // whatever the worker does is out of date
    hasFailed_ = false;
    const auto start = tools_.clock();
    auto [job, changed] = startJob(complete_, state_, document, nextDerivedData(document, state_), cache_);
    // New columns change a table from its first row on, but the caret is where the text is new.
    changed = std::max(changed, firstEdited(state_, job->state()));
    // Nothing changed on the pages that there are: then nothing has to be reached either. If the end was
    // deleted, `changed` is behind the last leaf.
    const bool hasGoal =
        state_.isComplete() || changed < std::max(state_.leaves->all.size(), job->state().leaves->all.size());
    while (job->step()) {
        const LayoutState& now = job->state();
        if ((!hasGoal || (changed < now.leaves->all.size() && hasTextOf(now, changed))) &&
            (now.pages.size() >= visibleEnd_ || tools_.clock() - start >= budget))
            break;
    }
    job_ = std::move(job);
    publish(isAnother);
} catch (...) {
    if (job_) // the pages of the version before
        delay_.start();
    fail();
}

void LayoutController::ensureLaidOut(const Position& position) {
    if (!job_)
        return;
    if (const Ref<Story> note = noteAround(state_.document, position.block)) {
        // It is with its reference, or begins on the next page, and can go on over others.
        if (const std::optional<Position> reference = referenceTo(state_.document, note->id))
            ensureLaidOut(*reference);
        while (job_ && !state_.isComplete() && !Geometry(state_).caretRect({position, Affinity::After}))
            ensurePage(state_.pages.size());
        return;
    }
    const std::vector<Leaf>& leaves = state_.leaves->all;
    const auto found = std::ranges::find(leaves, position.block, &Leaf::id);
    const auto leaf = static_cast<std::size_t>(found - leaves.begin());
    if (!job_ || found == leaves.end() || hasTextOf(state_, leaf))
        return;
    layOutUntil([leaf](const LayoutState& state) { return hasTextOf(state, leaf); });
}

void LayoutController::ensurePage(std::size_t page) {
    if (job_ && state_.pages.size() <= page)
        layOutUntil([page](const LayoutState& state) { return state.pages.size() > page; });
}

void LayoutController::layOutUntil(const std::function<bool(const LayoutState&)>& isEnough) try {
    constexpr std::chrono::milliseconds patience{200};
    const auto start = tools_.clock();
    bool isWaiting = false;
    const auto restore = qScopeGuard([&isWaiting] {
        if (isWaiting)
            QGuiApplication::restoreOverrideCursor();
    });
    while (!isEnough(job_->state()) && job_->step())
        if (!isWaiting && tools_.clock() - start > patience) {
            QGuiApplication::setOverrideCursor(Qt::WaitCursor);
            isWaiting = true;
        }
    publish();
} catch (...) {
    job_.reset(); // left half done
    delay_.start();
    fail();
}

// Takes over what the job has done, and leaves the rest to the worker.
void LayoutController::publish(bool isAnother, bool isSettled) {
    hasFailed_ = false;
    if (job_)
        state_ = job_->state();
    if (state_.isComplete()) {
        ++generation_;
        delay_.stop();
        job_.reset();
        complete_ = state_;
        isSettled_ = isSettled || LayoutPasses(state_, cache_).isDone();
        if (!isSettled_)
            delay_.start();
    } else {
        isSettled_ = false;
        delay_.start();
    }
    std::vector<Ref<PageLayout>> next = state_.pages;
    if (!isAnother && !state_.isComplete() && pages_.size() > next.size())
        next.insert(next.end(), pages_.begin() + static_cast<std::ptrdiff_t>(next.size()), pages_.end());
    const auto differs = std::ranges::mismatch(pages_, next);
    const auto first = static_cast<std::size_t>(differs.in2 - next.begin());
    std::size_t last = std::max(pages_.size(), next.size());
    while (pages_.size() == next.size() && last > first && pages_[last - 1] == next[last - 1])
        --last;
    pages_ = std::move(next);
    Q_EMIT layoutChanged(first, last);
}

void LayoutController::fail() {
    hasFailed_ = true;
    Q_EMIT layoutFailed();
}

void LayoutController::startWorker() {
    {
        const std::scoped_lock lock(mutex_);
        task_ = Task{generation_, complete_, state_};
    }
    hasTask_.notify_one();
}

void LayoutController::takeResult() {
    std::optional<Result> result;
    {
        const std::scoped_lock lock(mutex_);
        result = std::exchange(result_, std::nullopt);
    }
    if (!result || result->generation != generation_)
        return;
    if (!result->state) {
        fail();
        return;
    }
    // The pages that were done here stay the same objects, but for those with other page numbers.
    std::vector<Ref<PageLayout>>& pages = result->state->pages;
    for (std::size_t i = 0; i < std::min(pages.size(), state_.pages.size()); ++i)
        if (*pages[i] == *state_.pages[i])
            pages[i] = state_.pages[i];
    state_ = *std::move(result->state);
    job_.reset();
    publish(false, true);
}

void LayoutController::work(const std::stop_token& stop) {
    std::unique_ptr<TextShaper> shaper;
    std::optional<FlowCache> cache;
    while (true) {
        std::optional<Task> task;
        {
            std::unique_lock lock(mutex_);
            if (!hasTask_.wait(lock, stop, [this] { return task_.has_value(); }))
                return;
            task = std::exchange(task_, std::nullopt);
        }
        if (!task) // never
            continue;
        const std::uint64_t generation = task->generation;
        const auto isOutOfDate = [&] { return stop.stop_requested() || generation_ != generation; };
        Result result{generation, std::nullopt};
        try {
            if (!cache) {
                shaper = tools_.makeShaper();
                cache.emplace(*shaper, lines_);
            }
            const LayoutState& newest = task->partial;
            const Start start = startJob(task->complete, newest, newest.document, newest.derived, *cache);
            while (!isOutOfDate() && start.job->step()) {
            }
            if (!isOutOfDate()) { // so it is complete
                LayoutPasses passes(start.job->state(), *cache);
                while (!isOutOfDate() && passes.step()) {
                }
                result.state = passes.state();
            }
        } catch (...) { // the cache may be left half done
            cache.reset();
            shaper.reset();
        }
        if (isOutOfDate())
            continue;
        // The signal within the lock, which takeResult() takes as well: this gives the order of the two
        // threads to the thread sanitizer, which does not see the lock of Qt's event queue.
        const std::scoped_lock lock(mutex_);
        result_ = std::move(result);
        Q_EMIT workerFinished(QPrivateSignal());
    }
}

} // namespace de
