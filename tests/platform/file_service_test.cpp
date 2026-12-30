#include "platform/file_service.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/resource.h>
#endif

#ifdef Q_OS_MACOS
#include <sys/xattr.h>
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

using namespace de;

namespace {

constexpr std::uint64_t plenty = 1'000'000;

void put(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes) == bytes.size());
}
QByteArray contentOf(const QString& path) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}
QStringList namesIn(const QString& folder) {
    return QDir(folder).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
}
FileStamp stampOf(const QString& path) {
    auto source = FileSource::open(path, plenty);
    REQUIRE(source.ok());
    auto stamp = source.value()->stamp({});
    REQUIRE(stamp.ok());
    return stamp.value();
}

FileWriter writerOf(const QByteArray& bytes) {
    return [bytes](ByteSink& sink, const CancelToken&) -> Result<LossReport> {
        for (qsizetype at = 0; at < bytes.size(); at += 5'000) {
            const QByteArray piece = bytes.mid(at, 5'000);
            if (auto done = sink.write(std::as_bytes(std::span(piece))); !done)
                return done.error();
        }
        LossReport report;
        report.add(LossSeverity::Lost, LossCode::UnknownElement, u"note");
        return report;
    };
}
// Always, where Qt knows no permissions of others.
bool isPrivate(const QString& path) {
#ifdef Q_OS_UNIX
    constexpr auto others = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                            QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
    return (QFile::permissions(path) & others) == 0;
#else
    return !path.isEmpty();
#endif
}
Error broken() { return {ErrorCode::InvalidArgument, "broken on purpose", {}}; }

// A folder with an old file, and one for what is being written.
struct Place {
    QTemporaryDir directory;
    QString folder = directory.filePath("documents"), ours = directory.filePath("ours");
    QString target = folder + "/old.docx";
    QByteArray before = "the old content", after = QByteArray(50'000, 'n');
    std::optional<FileStamp> known;

    Place() {
        REQUIRE(QDir().mkpath(folder));
        put(target, before);
        known = stampOf(target);
    }
    // All steps one after the other, as the app does them when no question comes up.
    Result<Replaced> save(const FileWriter& write, const FileCheck& check = {},
                          const CancelToken& cancel = {},
                          const std::function<void()>& beforeCommit = {}) const {
        auto written = writeFile(ours, write, check, cancel);
        if (!written)
            return written.error();
        return replaceFile(*written.value(), target, known, cancel, beforeCommit);
    }
    void checkUntouched() const {
        CHECK(contentOf(target) == before);
        CHECK(namesIn(folder) == QStringList("old.docx"));
        CHECK(namesIn(ours).isEmpty());
    }
};

// False where permissions stop nobody: folders on Windows, and root.
bool canWriteIn(const QString& folder) {
    QFile file(folder + "/probe");
    const bool isOpen = file.open(QIODevice::WriteOnly);
    if (isOpen)
        file.remove();
    return isOpen;
}

#ifdef Q_OS_UNIX
// While it lives, the system lets no file grow above this, as on a disk that is full.
class FullDisk {
public:
    explicit FullDisk(rlim_t bytes) : signal_(std::signal(SIGXFSZ, SIG_IGN)) {
        REQUIRE(getrlimit(RLIMIT_FSIZE, &before_) == 0);
        const rlimit now{bytes, before_.rlim_max};
        REQUIRE(setrlimit(RLIMIT_FSIZE, &now) == 0);
    }
    ~FullDisk() {
        setrlimit(RLIMIT_FSIZE, &before_);
        std::signal(SIGXFSZ, signal_);
    }
    FullDisk(const FullDisk&) = delete;
    FullDisk(FullDisk&&) = delete;
    FullDisk& operator=(const FullDisk&) = delete;
    FullDisk& operator=(FullDisk&&) = delete;

private:
    rlimit before_{};
    void (*signal_)(int);
};
#endif

} // namespace

TEST_CASE("files: a file is read in any order, and its stamp is of all of it") {
    const Place place;
    auto source = FileSource::open(place.target, plenty);
    REQUIRE(source.ok());
    std::array<std::byte, 7> piece{};
    CHECK(source.value()->read(4, piece).value() == 7);
    CHECK(std::ranges::equal(piece, std::as_bytes(std::span("old con", 7))));
    CHECK(source.value()->read(0, piece).value() == 7);
    CHECK(source.value()->read(3, piece).value() == 7);
    CHECK(source.value()->read(1'000, piece).value() == 0);
    const FileStamp stamp = source.value()->stamp({}).value();
    CHECK(stamp.size == 15);
    CHECK(stamp.hash == QCryptographicHash::hash(place.before, QCryptographicHash::Sha256));
    CHECK(stamp.modified == QFileInfo(place.target).lastModified().toMSecsSinceEpoch());
    CHECK(std::optional(stamp) == place.known);
}

TEST_CASE("files: a file that changes after it was opened is noticed") {
    const Place place;
    const auto source = FileSource::open(place.target, plenty);
    REQUIRE(source.ok());
    CHECK_FALSE(source.value()->hasChanged());
    SECTION("the length") { put(place.target, "longer than the old content"); }
    SECTION("only the time") {
        QFile file(place.target);
        REQUIRE(file.open(QIODevice::ReadWrite));
        REQUIRE(file.setFileTime(QFileInfo(place.target).lastModified().addSecs(60),
                                 QFileDevice::FileModificationTime));
    }
#ifdef Q_OS_UNIX // Windows keeps the name of an open file
    SECTION("it is gone") { REQUIRE(QFile::remove(place.target)); }
#endif
    CHECK(source.value()->hasChanged());
}

TEST_CASE("files: what cannot be read says why") {
    const Place place;
    const auto messageOf = [](const QString& path, std::uint64_t most) {
        const auto source = FileSource::open(path, most);
        return source.ok() ? std::string() : source.error().message;
    };
    CHECK(messageOf(place.target, 15).empty());
    CHECK(FileSource::open(place.target, 14).error().code == ErrorCode::LimitExceeded);
    CHECK(messageOf(place.folder + "/none.docx", plenty) == "the file does not exist");
    CHECK(messageOf(place.folder, plenty) == "it is not a file");

    // It grows behind our back.
    auto source = FileSource::open(place.target, 20);
    REQUIRE(source.ok());
    put(place.target, QByteArray(21, 'x'));
    std::vector<std::byte> all(30);
    CHECK_FALSE(source.value()->read(0, all).ok());

    if (QFile::setPermissions(place.target, QFileDevice::WriteOwner) && !QFileInfo(place.target).isReadable())
        CHECK(messageOf(place.target, plenty) == "Editions is not allowed to read the file");
}

TEST_CASE("files: a stopped read ends") {
    const Place place;
    auto source = FileSource::open(place.target, plenty);
    REQUIRE(source.ok());
    std::stop_source stop;
    stop.request_stop();
    CHECK_FALSE(source.value()->stamp(stop.get_token()).ok());
}

TEST_CASE("files: a save replaces the old file and leaves nothing else behind") {
    const Place place;
    QByteArray checked;
    const auto check = [&](ByteSource& source, const CancelToken&) -> Result<void> {
        const auto bytes = readAll(source, plenty).value();
        checked =
            QByteArray(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
        CHECK(contentOf(place.target) == place.before); // until it is checked
        return {};
    };
    const auto done = place.save(writerOf(place.after), check);
    REQUIRE(done.ok());
    CHECK(done.value().isDone);
    CHECK(checked == place.after);
    CHECK(contentOf(place.target) == place.after);
    CHECK(done.value().now == stampOf(place.target));
    CHECK(namesIn(place.folder) == QStringList("old.docx"));
    CHECK(namesIn(place.ours).isEmpty());
}

TEST_CASE("files: a new file is made, and one that is gone is made again") {
    Place place;
    REQUIRE(QFile::remove(place.target));
    REQUIRE(place.save(writerOf(place.after)).value().isDone); // it is still known
    CHECK(contentOf(place.target) == place.after);

    place.target = place.folder + "/new.docx";
    place.known.reset();
    REQUIRE(place.save(writerOf("new")).value().isDone);
    CHECK(contentOf(place.target) == "new");
}

TEST_CASE("files: the report of the writer is there before the file is replaced") {
    const Place place;
    const auto written = writeFile(place.ours, writerOf(place.after), {}, {});
    REQUIRE(written.ok());
    CHECK(written.value()->report.hasLoss());
    CHECK(contentOf(place.target) == place.before);
}

TEST_CASE("files: a save that fails at any step leaves the old file") {
    Place place;
    const FileWriter good = writerOf(place.after);

    SECTION("the writer") {
        const auto done = place.save([](ByteSink& sink, const CancelToken&) -> Result<LossReport> {
            CHECK(sink.write(std::as_bytes(std::span("half", 4))).ok());
            return broken();
        });
        CHECK(done.error().message == broken().message);
    }
    SECTION("the check") {
        const auto done =
            place.save(good, [](ByteSource&, const CancelToken&) -> Result<void> { return broken(); });
        CHECK(done.error().message == broken().message);
    }
    SECTION("the file is damaged after the check") {
        const auto done = place.save(good, [&](ByteSource&, const CancelToken&) -> Result<void> {
            QFile file(place.ours + "/" + namesIn(place.ours).constFirst());
            REQUIRE(file.open(QIODevice::ReadWrite));
            REQUIRE(file.seek(30'000));
            REQUIRE(file.write("x") == 1);
            return {};
        });
        CHECK(done.error().message == "the new file was damaged while it was written");
    }
    SECTION("stopped while it is written") {
        std::stop_source stop;
        const auto done = place.save(
            [&](ByteSink& sink, const CancelToken& cancel) {
                stop.request_stop();
                return good(sink, cancel);
            },
            {}, stop.get_token());
        CHECK_FALSE(done.ok());
    }
    SECTION("stopped at the last moment") {
        std::stop_source stop;
        CHECK_FALSE(place.save(good, {}, stop.get_token(), [&] { stop.request_stop(); }).ok());
    }
    SECTION("no folder for our own file") {
        put(place.ours, "a file has its name");
        CHECK(place.save(good).error().message == "the file cannot be written");
        REQUIRE(QFile::remove(place.ours));
    }
    SECTION("the file is write-protected") {
        REQUIRE(QFile::setPermissions(place.target, QFileDevice::ReadOwner | QFileDevice::ReadUser));
        if (QFileInfo(place.target).isWritable())
            SKIP("permissions do not count here");
        CHECK(place.save(good).error().message == "the file is write-protected");
        place.checkUntouched();
        REQUIRE(QFile::setPermissions(place.target, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    }
    const auto restoreFolder = [&] {
        return QFile::setPermissions(place.folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                       QFileDevice::ExeOwner);
    };
    const auto protectFolder = [&] {
        REQUIRE(QFile::setPermissions(place.folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        if (canWriteIn(place.folder)) {
            restoreFolder();
            SKIP("permissions do not count here");
        }
    };
    SECTION("the folder is read-only") {
        protectFolder();
        CHECK(place.save(good).error().message == "Editions cannot write in this folder");
        REQUIRE(restoreFolder());
    }
#ifdef Q_OS_WIN
    SECTION("another program holds the file") {
        QFile other(place.target);
        REQUIRE(other.open(QIODevice::ReadOnly));
        CHECK_FALSE(place.save(good).ok());
        other.close();
    }
#else
    SECTION("the last step") {
        const auto done = place.save(good, {}, {}, [&] {
            const QStringList names = namesIn(place.folder);
            for (const QString& name : names) // what is about to take the place
                if (name != "old.docx")
                    REQUIRE(QFile::remove(place.folder + "/" + name));
            if (names.size() == 1) // on Linux it can have no name until then
                protectFolder();
        });
        REQUIRE(restoreFolder());
        CHECK_FALSE(done.ok());
    }
    SECTION("the disk is full while our own file is written") {
        const FullDisk full(20'000);
        CHECK_FALSE(place.save(good).ok());
    }
    SECTION("the disk is full while the new file is written") {
        std::optional<FullDisk> full;
        const auto done = place.save(good, [&](ByteSource&, const CancelToken&) -> Result<void> {
            full.emplace(20'000);
            return {};
        });
        CHECK(full.has_value());
        CHECK_FALSE(done.ok());
    }
#endif
    place.checkUntouched();
}

TEST_CASE("files: a folder that is gone is an error") {
    Place place;
    REQUIRE(QDir(place.folder).removeRecursively());
    const auto done = place.save(writerOf(place.after));
    REQUIRE_FALSE(done.ok());
    CHECK(done.error().message == "the folder does not exist any more");
    CHECK(namesIn(place.ours).isEmpty());
}

TEST_CASE("files: what another program has changed is not replaced") {
    Place place;
    // While ours is being written.
    const auto change = [&](const QByteArray& bytes) {
        return [&place, bytes](ByteSource&, const CancelToken&) -> Result<void> {
            put(place.target, bytes);
            return {};
        };
    };
    const auto done = place.save(writerOf(place.after), change("theirs"));
    REQUIRE(done.ok());
    CHECK_FALSE(done.value().isDone);
    CHECK(done.value().now == stampOf(place.target));
    CHECK(contentOf(place.target) == "theirs");
    CHECK(namesIn(place.folder) == QStringList("old.docx"));

    // The user agrees to replace that one, but not yet another.
    place.known = done.value().now;
    CHECK_FALSE(place.save(writerOf(place.after), change("theirs again")).value().isDone);
    CHECK(contentOf(place.target) == "theirs again");
    place.known = stampOf(place.target);
    CHECK(place.save(writerOf(place.after)).value().isDone);
    CHECK(contentOf(place.target) == place.after);
}

TEST_CASE(
    "files: the same content with another time counts as unchanged, another one of that size does not") {
    const Place place;
    const auto touch = [&] {
        QFile file(place.target);
        REQUIRE(file.open(QIODevice::ReadWrite));
        REQUIRE(file.setFileTime(QFileInfo(place.target).lastModified().addSecs(60),
                                 QFileDevice::FileModificationTime));
    };
    put(place.target, QByteArray(place.before.size(), 'o'));
    touch();
    CHECK_FALSE(place.save(writerOf(place.after)).value().isDone);
    put(place.target, place.before);
    touch();
    CHECK(place.save(writerOf(place.after)).value().isDone);
}

#ifdef Q_OS_UNIX
TEST_CASE("files: a link stays, and the file behind it is replaced") {
    Place place;
    const QString file = place.target;
    place.target = place.directory.filePath("link.docx");
    REQUIRE(QFile::link(file, place.target));
    REQUIRE(place.save(writerOf(place.after)).value().isDone);
    CHECK(QFileInfo(place.target).isSymLink());
    CHECK(contentOf(file) == place.after);
    CHECK(namesIn(place.folder) == QStringList("old.docx"));
}

TEST_CASE("files: permissions of the old file stay") {
    const Place place;
    REQUIRE(QFile::setPermissions(place.target,
                                  QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup));
    const auto before = QFile::permissions(place.target);
    REQUIRE(place.save(writerOf(place.after)).value().isDone);
    CHECK(QFile::permissions(place.target) == before);
}
#endif

#ifdef Q_OS_MACOS
TEST_CASE("files: the tags of the Finder and the like stay") {
    const Place place;
    const QByteArray path = QFile::encodeName(place.target);
    const std::string tags("tags\0Red", 8);
    REQUIRE(setxattr(path, "com.apple.metadata:_kMDItemUserTags", tags.data(), tags.size(), 0, 0) == 0);
    REQUIRE(setxattr(path, "org.example.empty", "", 0, 0, 0) == 0);
    REQUIRE(place.save(writerOf(place.after)).value().isDone);
    std::string now(100, 'x');
    const ssize_t size = getxattr(path, "com.apple.metadata:_kMDItemUserTags", now.data(), now.size(), 0, 0);
    REQUIRE(size == 8);
    now.resize(8);
    CHECK(now == tags);
    CHECK(getxattr(path, "org.example.empty", nullptr, 0, 0, 0) == 0);
}
#endif

TEST_CASE("files: a private file is written all at once, and nobody else may read it") {
    const Place place;
    const QString target = place.ours + "/deep/kept.docx";
    const auto first = writePrivateFile(target, writerOf("first"), {});
    REQUIRE(first.ok());
    CHECK(first.value().hash == QCryptographicHash::hash("first", QCryptographicHash::Sha256));
    CHECK(first.value().report.items.size() == 1);
    CHECK(isPrivate(target));
    CHECK(isPrivate(place.ours + "/deep"));
    const auto look = [&] {
        CHECK(contentOf(target) == "first");
        for (const QString& each : namesIn(place.ours + "/deep")) // the unfinished one too
            CHECK(isPrivate(place.ours + "/deep/" + each));
    };
    CHECK(writePrivateFile(target, writerOf("second"), {}, look).ok());
    CHECK(contentOf(target) == "second");

    CHECK_FALSE(writePrivateFile(target,
                                 [](ByteSink& sink, const CancelToken&) -> Result<LossReport> {
                                     CHECK(sink.write(std::as_bytes(std::span("half", 4))).ok());
                                     return broken();
                                 },
                                 {})
                    .ok());
    std::stop_source stop;
    CHECK_FALSE(
        writePrivateFile(target, writerOf("third"), stop.get_token(), [&] { stop.request_stop(); }).ok());
#ifdef Q_OS_UNIX
    {
        const FullDisk full(1'000);
        const auto done = writePrivateFile(target, writerOf(place.after), {});
        CHECK_FALSE(done.ok());
    }
#endif
    CHECK(contentOf(target) == "second");
    CHECK(namesIn(place.ours + "/deep") == QStringList("kept.docx"));
}
