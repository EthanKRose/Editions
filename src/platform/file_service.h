#pragma once

#include "core/base/result.h"
#include "io/base/byte_stream.h"
#include "io/base/cancel_token.h"
#include "io/base/loss_report.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace de {

// Reading and safe writing of the files of the user (docs/SPEC.md 8.7). All of it waits for the disk, so call
// it on a worker. The messages of the errors are for the user.

// By which a file is known again.
struct FileStamp {
    std::uint64_t size = 0;
    std::int64_t modified = 0; // in milliseconds since 1970
    QByteArray hash;           // SHA-256
    friend bool operator==(const FileStamp&, const FileStamp&) = default;
};

// Reads a file, which stays open meanwhile.
class FileSource : public ByteSource {
public:
    // Only a regular file, or a link to one, of at most so many bytes.
    static Result<std::unique_ptr<FileSource>> open(const QString& path, std::uint64_t mostBytes);

    Result<std::size_t> read(std::uint64_t offset, std::span<std::byte> into) override;
    // Of what was read. Reads what nobody has read yet.
    Result<FileStamp> stamp(const CancelToken& cancel);
    // Whether there is another file or content in this place since it was opened: then what was read may be
    // of both, and no stamp fits it.
    bool hasChanged() const;

private:
    FileSource(const QString& path, std::uint64_t mostBytes) : file_(path), most_(mostBytes) {}

    QFile file_;
    std::uint64_t most_;
    std::uint64_t size_ = 0; // both as it was opened
    std::int64_t modified_ = 0;
    std::uint64_t hashed_ = 0; // so many bytes from the beginning are in hash_
    QCryptographicHash hash_{QCryptographicHash::Sha256};
};

// Complete, in a folder of ours, before the file of the user is touched. Destroying it removes the file.
struct WrittenFile {
    explicit WrittenFile(QString where) : path(std::move(where)) {}
    ~WrittenFile() { QFile::remove(path); }
    WrittenFile(const WrittenFile&) = delete;
    WrittenFile(WrittenFile&&) = delete;
    WrittenFile& operator=(const WrittenFile&) = delete;
    WrittenFile& operator=(WrittenFile&&) = delete;

    QString path;
    QByteArray hash;
    LossReport report; // of the writer
};

using FileWriter = std::function<Result<LossReport>(ByteSink&, const CancelToken&)>;
using FileCheck = std::function<Result<void>(ByteSource&, const CancelToken&)>;

// Writes into a new file in the folder, which is made if need be, and lets `check` read it again; that may be
// empty.
Result<std::shared_ptr<const WrittenFile>> writeFile(const QString& folder, const FileWriter& write,
                                                     const FileCheck& check, const CancelToken& cancel);

struct Replaced {
    bool isDone = false;
    FileStamp now; // of the target. If it is not done, another program has changed it to this
};

// Puts what was written in the place of the target, all at once. On failure and after a stop, the target is
// as it was. `known` is what the target was when it was read or written last: if it is something else now,
// nothing happens. Empty: the user has agreed to replace whatever is there. A target that is gone is made
// again. A link stays, and the file that it leads to is replaced. `beforeCommit` is for tests: it comes when
// all is written, right before the one step that replaces the file.
Result<Replaced> replaceFile(const WrittenFile& written, const QString& target,
                             const std::optional<FileStamp>& known, const CancelToken& cancel,
                             const std::function<void()>& beforeCommit = {});

struct PrivateFile {
    QByteArray hash;
    LossReport report; // of the writer
};

// Writes a file of ours that only this user may read, and makes its folder if need be. The target gets it all
// at once, or on failure and after a stop stays as it was. `beforeCommit` as above.
Result<PrivateFile> writePrivateFile(const QString& target, const FileWriter& write,
                                     const CancelToken& cancel,
                                     const std::function<void()>& beforeCommit = {});

} // namespace de
