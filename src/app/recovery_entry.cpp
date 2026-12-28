#include "app/recovery_entry.h"

#include "app/loss_texts.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTimeZone>
#include <QUuid>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>

namespace de {

namespace {

constexpr qint64 longestNote = 4'000'000; // the lists of losses are much shorter

bool isIn(const std::vector<LossItem>& list, const LossItem& item) {
    return std::ranges::any_of(
        list, [&](const LossItem& each) { return each.code == item.code && each.detail == item.detail; });
}

QJsonArray toJson(const std::vector<LossItem>& items) {
    QJsonArray result;
    for (const LossItem& each : items)
        result += QJsonObject{{QStringLiteral("code"), static_cast<int>(each.code)},
                              {QStringLiteral("detail"), QString::fromStdU16String(each.detail)},
                              {QStringLiteral("count"), each.count}};
    return result;
}
// Only what is lost is kept there.
std::vector<LossItem> itemsFrom(const QJsonValue& value) {
    std::vector<LossItem> result;
    for (const auto each : value.toArray()) {
        const int code = std::clamp(each[QStringLiteral("code")].toInt(), 0, 255);
        result.push_back({LossSeverity::Lost, static_cast<LossCode>(code),
                          each[QStringLiteral("detail")].toString().toStdU16String(),
                          std::max(each[QStringLiteral("count")].toInt(), 1), std::nullopt});
    }
    return result;
}

QByteArray toJson(const FileState& file, const QByteArray& documentHash) {
    QJsonObject note{{QStringLiteral("document"), QString::fromLatin1(documentHash.toHex())},
                     {QStringLiteral("path"), file.path},
                     {QStringLiteral("isPartial"), file.isPartial},
                     {QStringLiteral("accepted"), toJson(file.acceptedLosses)},
                     {QStringLiteral("missing"), toJson(file.missing)}};
    if (file.stamp)
        note[QStringLiteral("stamp")] =
            QJsonObject{{QStringLiteral("size"), static_cast<qint64>(file.stamp->size)},
                        {QStringLiteral("modified"), static_cast<qint64>(file.stamp->modified)},
                        {QStringLiteral("hash"), QString::fromLatin1(file.stamp->hash.toHex())}};
    return QJsonDocument(note).toJson();
}

} // namespace

RecoveryEntry::RecoveryEntry(const QString& folder)
    : RecoveryEntry(folder, QUuid::createUuid().toString(QUuid::WithoutBraces)) {}

RecoveryEntry::RecoveryEntry(const QString& folder, const QString& id)
    : folder_(folder), id_(id), base_(folder + QChar('/') + id), lock_(base_ + QStringLiteral(".lock")) {
    lock_.setStaleLockTime(0); // it is given up only if its app has ended, however long that runs
}

std::vector<std::shared_ptr<RecoveryEntry>> RecoveryEntry::findAll(const QString& folder) {
    QSet<QString> ids;
    if (!folder.isEmpty())
        for (const QString& name : QDir(folder).entryList(QDir::Files | QDir::Hidden))
            if (const QString id = name.section(QChar('.'), 0, 0); !QUuid::fromString(id).isNull())
                ids += id;
    std::vector<std::shared_ptr<RecoveryEntry>> result;
    for (const QString& id : std::as_const(ids)) {
        std::shared_ptr<RecoveryEntry> entry(new RecoveryEntry(folder, id));
        const bool hasDocument = QFileInfo(entry->documentPath()).isFile();
        // A lock is on the disk before the document. So if it cannot be read, a computer that died has left
        // it. A running app keeps an empty one from being removed on Windows, and elsewhere has none.
        if (qint64 process = 0; hasDocument && QFileInfo::exists(entry->lock_.fileName()) &&
                                !entry->lock_.getLockInfo(&process, nullptr, nullptr))
            QFile::remove(entry->lock_.fileName());
        // On a full disk there can be no lock, and still the document is offered.
        if (!entry->takeLock() && (!hasDocument || entry->lock_.error() == QLockFile::LockFailedError))
            continue;
        if (!hasDocument) {
            entry->remove();
            continue;
        }
        entry->readNote();
        result.push_back(std::move(entry));
    }
    std::ranges::sort(result, std::greater{}, [](const auto& each) { return each->time(); });
    return result;
}

bool RecoveryEntry::takeLock() { return lock_.isLocked() || lock_.tryLock(0); }

void RecoveryEntry::readNote() {
    QFile note(notePath());
    if (!QFileInfo(note).isFile() || !note.open(QIODevice::ReadOnly)) // opening a pipe would wait
        return;
    const QJsonDocument read = QJsonDocument::fromJson(note.read(longestNote));
    hash_ = QByteArray::fromHex(read[QStringLiteral("document")].toString().toLatin1());
    const QString path = read[QStringLiteral("path")].toString();
    if (QDir::isAbsolutePath(path)) {
        file_.path = path;
        if (const QJsonValue stamp = read[QStringLiteral("stamp")]; stamp.isObject())
            file_.stamp = FileStamp{
                static_cast<std::uint64_t>(std::max<qint64>(stamp[QStringLiteral("size")].toInteger(), 0)),
                stamp[QStringLiteral("modified")].toInteger(),
                QByteArray::fromHex(stamp[QStringLiteral("hash")].toString().toLatin1())};
    }
    file_.isPartial = read[QStringLiteral("isPartial")].toBool();
    file_.acceptedLosses = itemsFrom(read[QStringLiteral("accepted")]);
    file_.missing = itemsFrom(read[QStringLiteral("missing")]);
}

Result<void> RecoveryEntry::write(const FileWriter& writer, const FileState& file, const CancelToken& cancel,
                                  const std::function<void(const QString&)>& beforeRename,
                                  std::int64_t moment) {
    const auto put = [&](const QString& path, const FileWriter& content) {
        return writePrivateFile(path, content, cancel, [&] {
            if (beforeRename)
                beforeRename(path);
        });
    };
    // Of the document that is there: whose it is, and what it does not have.
    const auto putNote = [&](const std::vector<LossItem>& alsoMissing) -> Result<void> {
        file_ = file;
        for (const LossItem& each : alsoMissing)
            if (!isIn(file_.missing, each))
                file_.missing.push_back(each);
        const auto done =
            put(notePath(),
                [text = toJson(file_, hash_)](ByteSink& sink, const CancelToken&) -> Result<LossReport> {
                    if (const auto written = sink.write(std::as_bytes(std::span(text))); !written)
                        return written.error();
                    return LossReport();
                });
        return done ? Result<void>() : done.error();
    };

    QDir().mkpath(folder_);
    if (!takeLock())
        return Error{ErrorCode::InvalidArgument, "Editions cannot write in its own folder",
                     folder_.toStdString()};
    // Saved somewhere else since then: a crash while the new document is written must not lead to the old
    // file.
    if (QFileInfo::exists(documentPath()) && (file.path != file_.path || file.stamp != file_.stamp))
        if (const auto done = putNote(std::vector(file_.missing)); !done)
            return done.error();
    const auto written = put(documentPath(), writer);
    if (!written)
        return written.error();
    moment_ = moment;
    hash_ = written.value().hash;
    return putNote(itemsOf(written.value().report, LossSeverity::Lost));
}

bool RecoveryEntry::remove() {
    // The document first: a crash after it leaves nothing that would be offered.
    if (!QFile::remove(documentPath()) && QFileInfo::exists(documentPath()))
        return false;
    QDir folder(folder_);
    for (const QString& name : folder.entryList({id_ + QStringLiteral(".*")}, QDir::Files | QDir::Hidden))
        if (folder.filePath(name) != lock_.fileName())
            folder.remove(name);
    lock_.unlock();
    return true;
}

QDateTime RecoveryEntry::time() const {
    return QFileInfo(documentPath()).lastModified(QTimeZone::UTC).toLocalTime();
}

} // namespace de
