#pragma once

#include "app/document_session.h"
#include "core/base/result.h"
#include "io/base/cancel_token.h"
#include "platform/file_service.h"

#include <QByteArray>
#include <QDateTime>
#include <QLockFile>
#include <QString>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace de {

// What is kept of one document in case Editions or the computer ends unexpectedly (docs/SPEC.md 8.7): in one
// folder of ours <uuid>.docx, <uuid>.json with what the document does not say itself, and <uuid>.lock, which
// is held by the app that has the document open. Destroying it gives the lock back and leaves the files: only
// remove() deletes them. For one thread at a time.
class RecoveryEntry {
public:
    // A new one, of which nothing is on the disk yet.
    explicit RecoveryEntry(const QString& folder);

    // Those that no running app holds, the newest first. They are held from then on. What a crash has left
    // without a document is deleted.
    static std::vector<std::shared_ptr<RecoveryEntry>> findAll(const QString& folder);

    // The document first and then the JSON, each all at once. So after a crash both are there as they were,
    // or both are new, or the document is new and the JSON is the one before: then its hash is not that of
    // the document. `beforeRename` gets the name of each right before it takes its place.
    // `moment` is a number of the caller for this version of the document.
    Result<void> write(const FileWriter& writer, const FileState& file, const CancelToken& cancel,
                       const std::function<void(const QString&)>& beforeRename = {}, std::int64_t moment = 0);
    std::int64_t moment() const { return moment_; } // of the last document that has taken its place
    // False if the document is still there.
    bool remove();

    QString documentPath() const { return base_ + QStringLiteral(".docx"); }
    QDateTime time() const;                         // when the document was written
    const FileState& file() const { return file_; } // of the file of the user; nothing if the JSON is damaged
    // The same for the document that was read from here, with the addresses of its pictures.
    FileState fileOf(const Document& document) const;
    // Whether the JSON was written with this document.
    bool belongsTo(const QByteArray& documentHash) const { return hash_ == documentHash; }

private:
    RecoveryEntry(const QString& folder, const QString& id);
    QString notePath() const { return base_ + QStringLiteral(".json"); }
    bool takeLock();
    void readNote();

    QString folder_, id_, base_;
    QLockFile lock_;
    FileState file_;
    std::map<QByteArray, std::string> addresses_; // of the pictures in the note, by their hash
    QByteArray hash_;
    std::int64_t moment_ = 0;
};

} // namespace de
