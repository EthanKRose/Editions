#pragma once

#include "core/edit/editor.h"
#include "layout/flow_cache.h"
#include "layout/layout_state.h"
#include "layout/page_builder.h"
#include "layout/text_shaper.h"

#include <QObject>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <vector>

namespace de {

// What a LayoutController works with; tests bring their own.
struct LayoutTools {
    LayoutTools(); // the fonts of Qt, the steady clock and 50 ms

    std::function<std::unique_ptr<TextShaper>()> makeShaper; // called once on each thread
    Clock clock;                                             // for the budget
    std::chrono::milliseconds workerDelay;                   // from the last edit to the start of the worker
};

// Keeps the pages of one document up to date while it is edited (docs/SPEC.md 7.10). After a change, it lays
// out what the user sees at once, for about 6 ms, and leaves the rest to a thread of its own.
//
// Threads. Call everything from the thread of this object, which has an event loop; signals come there too,
// but for workerFinished(). What is returned may be read on any thread once it is copied. The worker has its
// own shaper and its own FlowCache, because neither may be shared, and gets and returns immutable values.
// Only the store of lines is for both, so that a key far down needs no new lines for the pages before it.
//
// The worker also does the passes for page numbers (SPEC 7.8). Until it is done, those of the last layout
// show, and a document that was just opened shows what was saved in it.
//
// Destroying the controller stops the worker and waits for it, at most for the lines of one
// paragraph.
class LayoutController : public QObject {
    Q_OBJECT

public:
    static constexpr std::chrono::milliseconds budget{6};

    explicit LayoutController(QObject* parent = nullptr, LayoutTools tools = {});
    ~LayoutController() override;
    LayoutController(const LayoutController&) = delete;
    LayoutController(LayoutController&&) = delete;
    LayoutController& operator=(const LayoutController&) = delete;
    LayoutController& operator=(LayoutController&&) = delete;

    // The first version of the document, in the place of any other.
    void setDocument(Document document);
    // The next version. Lays out at once until the pages agree with the old ones, or else to the end of the
    // visible pages or of the budget, but at least the paragraph where the change begins.
    void documentChanged(const Change& change) { showVersion(change.after); }
    // The same for any version, also one that the editor does not have, such as a preview. It becomes the
    // base for the next one, which is right for all: only the pages count, not where they come from.
    void showVersion(const Document& document) { layOut(document, false); }
    // Layout is urgent up to this page, which is not one of them.
    void setVisibleEnd(std::size_t page) { visibleEnd_ = page; }
    // Before a Geometry is asked about a click, a caret or a key, the place must be in state(). These two see
    // to that. They show a wait cursor after 200 ms.
    //
    // Lays out at once up to the end of the paragraph, however long it takes. For one in a note, up to
    // the page with it. Nothing for a block of another story.
    void ensureLaidOut(const Position& position);
    // The same up to and with this page, or the end of the document. For a click on an old one of pages(),
    // whose text may be gone.
    void ensurePage(std::size_t page);

    // The pages of the newest version, from the first one on: all, or as far as layout has got. Valid until
    // the next call or event. Never null of a document once there was one.
    const LayoutState& state() const { return state_; }
    // Whether state() is complete and its page numbers are those of its pages, or as close as they get: what
    // paper needs. When that comes about, layoutChanged() says so.
    bool isSettled() const { return isSettled_; }
    // Whether the last try ended with layoutFailed(). showVersion() tries again.
    bool hasFailed() const { return hasFailed_; }
    // The last version of which all pages were made. While state() is not complete, pages() behind it are
    // mostly those of this one.
    const LayoutState& lastComplete() const { return complete_; }
    // The pages to show: those of state(), and while that is not complete, older ones in place of the rest.
    std::span<const Ref<PageLayout>> pages() const { return pages_; }

Q_SIGNALS:
    // After each change, and when the rest is done. The pages from `first` up to but not including `last` are
    // others than before; there may be none.
    void layoutChanged(std::size_t first, std::size_t last);
    // Pages could not be made, at once or by the worker, for example for want of memory. The state stays as
    // it is, and the next change tries again.
    void layoutFailed();
    // Comes from the thread of the worker, before the result is taken.
    void workerFinished(QPrivateSignal);

private:
    struct Task {
        std::uint64_t generation = 0;
        LayoutState complete, partial; // partial is of the document to lay out
    };
    struct Result {
        std::uint64_t generation = 0;
        std::optional<LayoutState> state; // empty: failed
    };

    void layOut(const Document& document, bool isAnother);
    void layOutUntil(const std::function<bool(const LayoutState&)>& isEnough); // needs a job
    // `isAnother`: document, whose pages may not stand beside the old ones. `isSettled`: the page numbers are
    // those of the pages, or as close as they get; else that is looked at.
    void publish(bool isAnother = false, bool isSettled = false);
    void fail();
    void startWorker();
    void takeResult();
    void work(const std::stop_token& stop);

    LayoutTools tools_;
    std::unique_ptr<TextShaper> shaper_;
    std::shared_ptr<LineStore> lines_; // of both threads
    FlowCache cache_;
    LayoutState complete_, state_;   // the last complete one, and the newest
    std::unique_ptr<LayoutJob> job_; // goes on from state_; null if that is complete
    std::vector<Ref<PageLayout>> pages_;
    bool isSettled_ = false;
    bool hasFailed_ = false;
    std::size_t visibleEnd_ = 1;
    QTimer delay_;

    std::atomic<std::uint64_t> generation_ = 0; // of state_; changed here, read by the worker
    std::mutex mutex_;                          // of the next two
    std::optional<Task> task_;
    std::optional<Result> result_;
    std::condition_variable_any hasTask_;
    std::jthread worker_; // the last member, so that it ends first
};

} // namespace de
