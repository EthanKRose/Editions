#pragma once

#include "app/file_tools.h"
#include "core/edit/editor.h"
#include "platform/background_job.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <memory>
#include <stop_token>

namespace de {

class DocumentSession;
class RecoveryEntry;

// Keeps a copy of a changed document in the folder for recovery (docs/SPEC.md 8.7), some time after the first
// change that is not saved, and again as long as changes come. Only the snapshot is taken on the thread of
// the user interface, to which this belongs. End it with retire(), so that nobody waits for the disk.
class Autosave : public QObject {
    Q_OBJECT

public:
    // The session must live until retire().
    Autosave(DocumentSession& session, FileTools tools);
    ~Autosave() override;
    Autosave(const Autosave&) = delete;
    Autosave(Autosave&&) = delete;
    Autosave& operator=(const Autosave&) = delete;
    Autosave& operator=(Autosave&&) = delete;

    // The document is what was in this entry.
    void goOnWith(std::shared_ptr<RecoveryEntry> entry);
    // The user does not need the copy any more: all is saved, or given up.
    void discard();
    // A save has taken its snapshot; it has reached the file of the user.
    void saveBegins() { savingAt_ = changes_; }
    void saveSucceeded();
    // Deletes it, when its work has ended. A copy that was not discarded stays for the next start.
    void retire();

Q_SIGNALS:
    void failed(const QString& why); // a part of a sentence; once, until it works again
    void works();                    // after it had failed

private:
    struct Task;

    void write();
    void afterWriting(const Task& task);
    void removeIfOutdated(); // the copy, by a save. Not while it is being written

    DocumentSession* session_; // null after retire()
    FileTools tools_;
    Subscription subscription_;
    std::shared_ptr<RecoveryEntry> entry_; // null: there is no copy
    // Moments, counted in changes of the document.
    std::int64_t changes_ = 0;
    std::int64_t begunAt_ = 0; // the last copy, whether it has succeeded or not
    std::int64_t savingAt_ = -1, savedAt_ = -1;
    bool hasNewFile_ = false; // since the copy that is being written was begun
    bool hasFailed_ = false;
    QElapsedTimer sinceBegin_; // of the last copy
    QTimer timer_;
    std::stop_source stop_;
    std::unique_ptr<BackgroundJob> job_;
};

} // namespace de
