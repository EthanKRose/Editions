#include "app/recovery_entry.h"

#include "app/loss_texts.h"
#include "layout/leaves.h"

#include <QCryptographicHash>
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
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <variant>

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

// How a text file was, by the names in the note.
struct Name {
    int value;
    const char* name;
};
constexpr std::array<Name, 4> formats{{{static_cast<int>(FileFormat::Docx), "docx"},
                                       {static_cast<int>(FileFormat::Rtf), "rtf"},
                                       {static_cast<int>(FileFormat::Text), "text"},
                                       {static_cast<int>(FileFormat::Markdown), "markdown"}}};
constexpr std::array<Name, 3> encodings{{{static_cast<int>(TextEncoding::Utf8), "utf-8"},
                                         {static_cast<int>(TextEncoding::Utf16Little), "utf-16le"},
                                         {static_cast<int>(TextEncoding::Utf16Big), "utf-16be"}}};
constexpr std::array<Name, 3> lineEndings{{{static_cast<int>(LineEnding::Lf), "lf"},
                                           {static_cast<int>(LineEnding::CrLf), "crlf"},
                                           {static_cast<int>(LineEnding::Cr), "cr"}}};

template <std::size_t count, class Value> QString nameOf(const std::array<Name, count>& names, Value value) {
    return QString::fromLatin1(std::ranges::find(names, static_cast<int>(value), &Name::value)->name);
}
// None if the note has no such name.
template <class Value, std::size_t count>
std::optional<Value> valueOf(const std::array<Name, count>& names, const QJsonValue& name) {
    for (const Name& each : names)
        if (name.toString() == QLatin1String(each.name))
            return static_cast<Value>(each.value);
    return {};
}

constexpr std::size_t mostText = 1'000'000;           // of what a Markdown file has beside its document
constexpr std::size_t mostPictureBytes = 100'000'000; // to be read again for each copy

QByteArray hashOf(const Blob& blob) {
    const std::span<const std::byte> bytes = blob.bytes();
    return QCryptographicHash::hash(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())),
                                    QCryptographicHash::Sha256);
}

QJsonObject toJson(const TextForm& form) {
    QJsonArray pictures;
    for (const NamedPicture& each : form.pictures)
        pictures += QJsonObject{{QStringLiteral("address"), QString::fromStdString(each.address)},
                                {QStringLiteral("hash"), QString::fromLatin1(hashOf(each.blob).toHex())}};
    return {{QStringLiteral("encoding"), nameOf(encodings, form.encoding)},
            {QStringLiteral("hasBom"), form.hasBom},
            {QStringLiteral("lineEnding"), nameOf(lineEndings, form.lineEnding)},
            {QStringLiteral("frontMatter"), QString::fromStdString(form.frontMatter)},
            {QStringLiteral("definitions"), QString::fromStdString(form.definitions)},
            {QStringLiteral("pictures"), pictures}};
}
// Without the pictures.
TextForm formFrom(const QJsonValue& value) {
    TextForm form;
    form.encoding =
        valueOf<TextEncoding>(encodings, value[QStringLiteral("encoding")]).value_or(TextEncoding::Utf8);
    form.hasBom = value[QStringLiteral("hasBom")].toBool();
    form.lineEnding =
        valueOf<LineEnding>(lineEndings, value[QStringLiteral("lineEnding")]).value_or(LineEnding::Lf);
    form.frontMatter = value[QStringLiteral("frontMatter")].toString().toStdString();
    form.definitions = value[QStringLiteral("definitions")].toString().toStdString();
    return form;
}

QByteArray toJson(const FileState& file, const QByteArray& documentHash) {
    QJsonObject note{{QStringLiteral("document"), QString::fromLatin1(documentHash.toHex())},
                     {QStringLiteral("path"), file.path},
                     {QStringLiteral("isPartial"), file.isPartial},
                     {QStringLiteral("accepted"), toJson(file.acceptedLosses)},
                     {QStringLiteral("missing"), toJson(file.missing)}};
    if (file.format) {
        note[QStringLiteral("format")] = nameOf(formats, *file.format);
        note[QStringLiteral("form")] = toJson(file.form);
    }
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
    file_.format = valueOf<FileFormat>(formats, read[QStringLiteral("format")]);
    const QJsonValue form = read[QStringLiteral("form")];
    file_.form = formFrom(form);
    for (const auto each : form[QStringLiteral("pictures")].toArray())
        addresses_.emplace(QByteArray::fromHex(each[QStringLiteral("hash")].toString().toLatin1()),
                           each[QStringLiteral("address")].toString().toStdString());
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
        TextForm& form = file_.form;
        std::vector<LossItem> alsoLost;
        if (form.frontMatter.size() + form.definitions.size() > mostText) {
            LossReport tooLong;
            if (!form.frontMatter.empty())
                tooLong.add(LossSeverity::Lost, LossCode::MarkupAsText, u"front matter");
            if (!form.definitions.empty())
                tooLong.add(LossSeverity::Lost, LossCode::MarkupAsText,
                            u"link definitions that nothing uses");
            form.frontMatter.clear();
            form.definitions.clear();
            alsoLost = std::move(tooLong.items);
        }
        std::size_t pictureBytes = 0;
        for (const NamedPicture& each : form.pictures)
            pictureBytes += each.blob.bytes().size();
        if (pictureBytes > mostPictureBytes)
            form.pictures.clear(); // the writer will tell it
        alsoLost.insert(alsoLost.end(), alsoMissing.begin(), alsoMissing.end());
        for (const LossItem& each : alsoLost)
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

FileState RecoveryEntry::fileOf(const Document& document) const {
    FileState result = file_;
    if (addresses_.empty())
        return result;
    result.form.pictures.clear();
    for (const Leaf& leaf : Leaves(document).all) {
        if (!leaf.paragraph)
            continue;
        for (const InlineObject& object : (*leaf.paragraph)->objects)
            if (const auto* image = std::get_if<Ref<Image>>(&object))
                if (const auto known = addresses_.find(hashOf((*image)->blob)); known != addresses_.end())
                    result.form.pictures.push_back({(*image)->blob, known->second});
    }
    return result;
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
