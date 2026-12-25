#include "platform/file_service.h"

#include "io/base/limits.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QTimeZone>

#ifdef Q_OS_MACOS
#include <sys/xattr.h>
#endif

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr qint64 blockSize = 262'144;

Error failed(const char* message, const QString& details = {}) {
    return {ErrorCode::InvalidArgument, message, details.toStdString()};
}

Error notWritten(const QFileDevice& file) {
    // Qt has this one for a disk without room.
    return failed(file.error() == QFileDevice::ResourceError ? "there is not enough room on the disk"
                                                             : "the file cannot be written",
                  file.errorString());
}

class FileSink : public ByteSink {
public:
    explicit FileSink(QFileDevice& file) : file_(file) {}
    Result<void> write(std::span<const std::byte> bytes) override {
        const auto* first = reinterpret_cast<const char*>(bytes.data());
        const auto length = static_cast<qint64>(bytes.size());
        if (file_.write(first, length) != length)
            return notWritten(file_);
        hash.addData(QByteArrayView(first, length));
        return {};
    }

    QCryptographicHash hash{QCryptographicHash::Sha256};

private:
    QFileDevice& file_;
};

// In UTC, as the time zones of the C library are not for several threads.
std::int64_t changeTime(const QString& path) {
    return QFileInfo(path).lastModified(QTimeZone::UTC).toMSecsSinceEpoch();
}

// What the target is now, if that is something else than what is known.
Result<std::optional<FileStamp>> otherStamp(const QString& target, const FileStamp& known,
                                            const CancelToken& cancel) {
    const QFileInfo info(target);
    if (!info.exists() ||
        (static_cast<std::uint64_t>(info.size()) == known.size && changeTime(target) == known.modified))
        return std::optional<FileStamp>();
    auto source = FileSource::open(target, UINT64_MAX);
    if (!source)
        return source.error();
    auto now = source.value()->stamp(cancel);
    if (!now)
        return now.error();
    if (source.value()->hasChanged())
        return failed("another program is changing it");
    if (now.value().hash == known.hash)
        return std::optional<FileStamp>();
    return std::optional(std::move(now).value());
}

#ifdef Q_OS_MACOS
// What the system keeps beside the content of a file, such as the tags of the Finder. A file that takes the
// place of another would lose it. What cannot be read or set is left out.
class ExtendedAttributes {
public:
    explicit ExtendedAttributes(const QString& path) {
        const QByteArray file = QFile::encodeName(path);
        constexpr ssize_t most = 1'048'576; // of each
        const ssize_t length = listxattr(file, nullptr, 0, 0);
        if (length <= 0 || length > most)
            return;
        QByteArray names(length, '\0');
        names.resize(
            std::max<ssize_t>(listxattr(file, names.data(), static_cast<std::size_t>(length), 0), 0));
        for (const QByteArray& name : names.split('\0')) {
            const ssize_t size = name.isEmpty() ? -1 : getxattr(file, name, nullptr, 0, 0, 0);
            if (size < 0 || size > most)
                continue;
            QByteArray value(size, '\0');
            if (getxattr(file, name, value.data(), static_cast<std::size_t>(size), 0, 0) == size)
                all_.emplace_back(name, value);
        }
    }
    void setOn(const QString& path) const {
        const QByteArray file = QFile::encodeName(path);
        for (const auto& [name, value] : all_)
            setxattr(file, name, value.data(), static_cast<std::size_t>(value.size()), 0, 0);
    }

private:
    std::vector<std::pair<QByteArray, QByteArray>> all_; // name and value
};
#endif

} // namespace

// ---- Reading ----

Result<std::unique_ptr<FileSource>> FileSource::open(const QString& path, std::uint64_t mostBytes) {
    const QFileInfo info(path);
    if (!info.exists())
        return failed("the file does not exist");
    if (!info.isFile()) // opening a pipe would wait
        return failed("it is not a file");
    std::unique_ptr<FileSource> result(new FileSource(path, mostBytes));
    result->modified_ = changeTime(path); // before it is opened, so that no change is missed
    if (!result->file_.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
        return failed(info.isReadable() ? "the file cannot be read"
                                        : "Editions is not allowed to read the file",
                      result->file_.errorString());
    result->size_ = static_cast<std::uint64_t>(result->file_.size());
    if (result->size_ > mostBytes)
        return tooLarge("the file", mostBytes);
    return result;
}

Result<std::size_t> FileSource::read(std::uint64_t offset, std::span<std::byte> into) {
    if (offset > static_cast<std::uint64_t>(file_.size()))
        return std::size_t{0};
    auto* first = reinterpret_cast<char*>(into.data());
    const qint64 length =
        file_.seek(static_cast<qint64>(offset)) ? file_.read(first, static_cast<qint64>(into.size())) : -1;
    if (length < 0)
        return failed("the file cannot be read", file_.errorString());
    const std::uint64_t end = offset + static_cast<std::uint64_t>(length);
    if (end > most_) // it has grown
        return tooLarge("the file", most_);
    if (offset <= hashed_ && end > hashed_) {
        const auto known = static_cast<qint64>(hashed_ - offset);
        hash_.addData(QByteArrayView(first + known, length - known));
        hashed_ = end;
    }
    return static_cast<std::size_t>(length);
}

Result<FileStamp> FileSource::stamp(const CancelToken& cancel) {
    std::vector<std::byte> block(static_cast<std::size_t>(blockSize));
    while (true) {
        if (cancel.stop_requested())
            return cancelledError();
        const auto length = read(hashed_, block);
        if (!length)
            return length.error();
        if (length.value() == 0)
            return FileStamp{hashed_, modified_, hash_.result()};
    }
}

bool FileSource::hasChanged() const {
    const QFileInfo now(file_.fileName());
    return !now.exists() || static_cast<std::uint64_t>(now.size()) != size_ ||
           changeTime(file_.fileName()) != modified_;
}

// ---- Writing ----

Result<std::shared_ptr<const WrittenFile>> writeFile(const QString& folder, const FileWriter& write,
                                                     const FileCheck& check, const CancelToken& cancel) {
    QDir().mkpath(folder);               // if that fails, so does the next step
    std::shared_ptr<WrittenFile> result; // before the file, since Windows removes none that is open
    QTemporaryFile file(folder + QStringLiteral("/writing-XXXXXX"));
    if (!file.open())
        return notWritten(file);
    file.setAutoRemove(false);
    result = std::make_shared<WrittenFile>(file.fileName());

    FileSink sink(file);
    auto report = write(sink, cancel);
    if (!report)
        return report.error();
    if (!file.flush())
        return notWritten(file);
    file.close();
    result->report = std::move(report).value();
    result->hash = sink.hash.result();

    if (check) {
        auto source = FileSource::open(result->path, UINT64_MAX);
        if (!source)
            return source.error();
        if (const auto done = check(*source.value(), cancel); !done)
            return done.error();
    }
    return std::shared_ptr<const WrittenFile>(result);
}

Result<Replaced> replaceFile(const WrittenFile& written, const QString& target,
                             const std::optional<FileStamp>& known, const CancelToken& cancel,
                             const std::function<void()>& beforeCommit) {
    const QFileInfo info(target);
    if (!info.isSymLink() && !info.absoluteDir().exists())
        return failed("the folder does not exist any more");
    if (info.exists() && !info.isWritable())
        return failed("the file is write-protected");
    QFile from(written.path);
    if (!from.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
        return failed("the new file cannot be read again", from.errorString());
    QSaveFile to(target); // writes beside the target, and follows a link to it
    if (!to.open(QIODevice::WriteOnly))
        return failed("Editions cannot write in this folder", to.errorString());

    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::vector<char> block(static_cast<std::size_t>(blockSize));
    std::uint64_t size = 0;
    while (true) {
        if (cancel.stop_requested())
            return cancelledError();
        const qint64 length = from.read(block.data(), blockSize);
        if (length < 0)
            return failed("the new file cannot be read again", from.errorString());
        if (length == 0)
            break;
        if (to.write(block.data(), length) != length)
            return notWritten(to);
        hash.addData(QByteArrayView(block.data(), length));
        size += static_cast<std::uint64_t>(length);
    }
    if (hash.result() != written.hash)
        return failed("the new file was damaged while it was written");
    if (!to.flush())
        return notWritten(to);

    if (known) { // as late as possible
        const auto other = otherStamp(target, *known, cancel);
        if (!other)
            return other.error();
        if (const std::optional<FileStamp>& now = other.value())
            return Replaced{false, *now};
    }
    if (beforeCommit)
        beforeCommit();
    if (cancel.stop_requested())
        return cancelledError();
#ifdef Q_OS_MACOS
    const ExtendedAttributes kept(target);
#endif
    if (!to.commit())
        return notWritten(to);
#ifdef Q_OS_MACOS
    kept.setOn(target);
#endif
    return Replaced{true, {size, changeTime(target), written.hash}};
}

Result<PrivateFile> writePrivateFile(const QString& target, const FileWriter& write,
                                     const CancelToken& cancel, const std::function<void()>& beforeCommit) {
    constexpr auto forUs = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    const QString folder = QFileInfo(target).absolutePath();
    QDir().mkpath(folder); // if that fails, so does the next step
    QFile::setPermissions(folder, forUs | QFileDevice::ExeOwner);
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(forUs))
        return notWritten(file);
    FileSink sink(file);
    auto report = write(sink, cancel);
    if (!report)
        return report.error();
    if (!file.flush())
        return notWritten(file);
    if (beforeCommit)
        beforeCommit();
    if (cancel.stop_requested())
        return cancelledError();
    if (!file.commit())
        return notWritten(file);
    return PrivateFile{sink.hash.result(), std::move(report).value()};
}

} // namespace de
