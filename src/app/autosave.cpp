#include "app/autosave.h"

#include "app/document_session.h"
#include "app/recovery_entry.h"
#include "core/derived/field_values.h"

#include <QCoreApplication>

#include <optional>
#include <utility>

namespace de {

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
    if (entry_ && isOutdated())
        entry_->remove();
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
    keptAt_ = changes_;
    hasNewFile_ = false;
    stop_ = {};
    auto task = std::make_shared<Task>();
    task->entry = entry_;
    // Not takeSaveSnapshot(), which would end the undo step of what is being typed.
    job_->start(
        [task, document = session_->editor().document(), file = session_->file(), write = tools_.write,
         beforeRename = tools_.beforeRecoveryRename, cancel = stop_.get_token()](const std::stop_token&) {
            const auto writer = [&](ByteSink& sink, const CancelToken& token) {
                return write(document, {computeFieldValues(document), {}}, sink, token);
            };
            task->result = task->entry->write(writer, file, cancel, beforeRename);
        },
        [this, task] { afterWriting(*task); });
}

void Autosave::afterWriting(const Task& task) {
    if (isOutdated()) { // saved or given up meanwhile
        entry_->remove();
        entry_.reset();
    }
    if (!session_) {
        deleteLater();
        return;
    }
    const bool isDone = task.result && task.result->ok();
    if (!isDone && entry_ && !std::exchange(hasFailed_, true))
        Q_EMIT failed(task.result ? QString::fromStdString(task.result->error().message)
                                  : tr("out of memory"));
    if (isDone && std::exchange(hasFailed_, false))
        Q_EMIT works();
    if (hasNewFile_ && entry_)
        timer_.start(0);
    else if (changes_ != keptAt_ || hasFailed_)
        timer_.start(tools_.autosaveDelay);
}

void Autosave::discard() {
    savedAt_ = changes_;
    timer_.stop();
    stop_.request_stop();
    if (std::exchange(hasFailed_, false))
        Q_EMIT works();
    if (!entry_ || job_->isRunning())
        return; // afterWriting() removes it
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
    if (job_->isRunning())
        return;
    if (entry_ && isOutdated()) {
        entry_->remove();
        entry_.reset();
    }
    timer_.start(0); // the copy has to know the file as it is now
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
