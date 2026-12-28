#include "app/autosave.h"

#include "app/document_session.h"
#include "app/recovery_entry.h"
#include "core/derived/field_values.h"

#include <QCoreApplication>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

using namespace std::chrono_literals;

namespace de {

namespace {

// Ends a file that would be too large to be opened again.
class LimitedSink : public ByteSink {
public:
    LimitedSink(ByteSink& sink, std::uint64_t mostBytes) : sink_(sink), most_(mostBytes), left_(mostBytes) {}
    Result<void> write(std::span<const std::byte> bytes) override {
        if (bytes.size() > left_)
            return tooLarge("the document is too large", most_);
        left_ -= bytes.size();
        return sink_.write(bytes);
    }

private:
    ByteSink& sink_;
    std::uint64_t most_, left_;
};

} // namespace

struct Autosave::Task {
    std::shared_ptr<RecoveryEntry> entry;
    std::optional<Result<void>> result; // none: out of memory
};

Autosave::Autosave(DocumentSession& session, FileTools tools)
    : session_(&session), tools_(std::move(tools)), job_(std::make_unique<BackgroundJob>()) {
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &Autosave::write);
    if (tools_.canSave() && !tools_.recoveryFolder.isEmpty())
        subscription_ = session.editor().onChange([this](const Change&) {
            ++changes_;
            if (!timer_.isActive() && !job_->isRunning())
                timer_.start(tools_.autosaveDelay);
        });
}

Autosave::~Autosave() {
    stop_.request_stop();
    job_.reset(); // waits
    removeIfOutdated();
}

void Autosave::goOnWith(std::shared_ptr<RecoveryEntry> entry) { entry_ = std::move(entry); }

void Autosave::write() {
    if (job_->isRunning())
        return;                             // it looks again when it has ended
    if (!session_->editor().isModified()) { // all was undone
        discard();
        return;
    }
    if (!entry_)
        entry_ = std::make_shared<RecoveryEntry>(tools_.recoveryFolder);
    begunAt_ = changes_;
    sinceBegin_.start();
    hasNewFile_ = false;
    stop_ = {};
    auto task = std::make_shared<Task>();
    task->entry = entry_;
    // Not takeSaveSnapshot(), which would end the undo step of what is being typed.
    job_->start(
        [task, document = session_->editor().document(), file = session_->file(), write = tools_.write,
         beforeRename = tools_.beforeRecoveryRename, moment = begunAt_, most = tools_.limits.docxFile,
         cancel = stop_.get_token()](const std::stop_token&) {
            const auto writer = [&](ByteSink& sink, const CancelToken& token) {
                LimitedSink limited(sink, most);
                return write(document, {computeFieldValues(document), {}}, limited, token);
            };
            task->result = task->entry->write(writer, file, cancel, beforeRename, moment);
        },
        [this, task] { afterWriting(*task); });
}

void Autosave::afterWriting(const Task& task) {
    removeIfOutdated(); // saved or given up meanwhile
    if (!session_) {
        deleteLater();
        return;
    }
    const bool isDone = task.result && task.result->ok();
    if (!isDone && !stop_.stop_requested() && entry_ && !std::exchange(hasFailed_, true))
        Q_EMIT failed(task.result ? QString::fromStdString(task.result->error().message)
                                  : tr("out of memory"));
    if (isDone && std::exchange(hasFailed_, false))
        Q_EMIT works();
    if (hasNewFile_)
        timer_.start(0);
    else if (changes_ != begunAt_ || hasFailed_) // the time that it took counts
        timer_.start(std::max(tools_.autosaveDelay - std::chrono::milliseconds{sinceBegin_.elapsed()}, 0ms));
}

void Autosave::discard() {
    savedAt_ = changes_;
    hasNewFile_ = false;
    timer_.stop();
    stop_.request_stop();
    if (std::exchange(hasFailed_, false))
        Q_EMIT works();
    if (!job_->isRunning()) // else afterWriting() does it
        removeIfOutdated();
}

void Autosave::removeIfOutdated() {
    if (!entry_ || entry_->moment() > savedAt_)
        return;
    entry_->remove();
    entry_.reset();
}

void Autosave::saveSucceeded() {
    if (savingAt_ == changes_) {
        discard();
        return;
    }
    savedAt_ = savingAt_;
    hasNewFile_ = true;
    stop_.request_stop(); // a copy that is being written, as it names the file of before
    if (job_->isRunning())
        return;
    removeIfOutdated();
    timer_.start(0);
}

void Autosave::retire() {
    session_ = nullptr;
    subscription_ = {};
    timer_.stop();
    disconnect();
    if (job_->isRunning())
        setParent(QCoreApplication::instance()); // which waits for it at the end
    else
        delete this;
}

} // namespace de
