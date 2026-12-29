#include "app/file_tools.h"
#include "app/recovery_entry.h"
#include "ui/editing.h"
#include "ui/fake_files.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <utility>

using namespace de;
using namespace de::test;

namespace {

constexpr int patience = 60'000; // for a machine that is very busy
constexpr const char* original = "The beginning.";

// A few intervals between two copies, in milliseconds (see crash_app.cpp), and the time that a slow machine
// may take for the writing itself.
qint64 mostLoss() { return 3 * qEnvironmentVariableIntegerValue("DE_CRASH_DELAY").value_or(100) + 5000; }

// The app in a process of its own, which is killed at the latest when this goes.
class App {
public:
    App(const QString& folder, const std::initializer_list<std::pair<const char*, QString>>& wishes,
        const QStringList& files = {}) {
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert("DE_CRASH_FOLDER", folder);
        for (const auto& [name, value] : wishes)
            environment.insert(name, value);
        process_.setProcessEnvironment(environment);
        process_.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        process_.start(QStringLiteral(DE_CRASH_APP), files);
    }
    ~App() { kill(); }
    App(const App&) = delete;
    App(App&&) = delete;
    App& operator=(const App&) = delete;
    App& operator=(App&&) = delete;

    void kill() {
        process_.kill();
        process_.waitForFinished(patience);
        read();
    }
    // Until it has said so many lines that begin so.
    bool waitFor(const char* beginning, qsizetype count = 1) {
        QElapsedTimer time;
        time.start();
        while (all(beginning).size() < count && time.elapsed() < patience) {
            if (!process_.waitForReadyRead(100) && process_.state() == QProcess::NotRunning) {
                read();
                return all(beginning).size() >= count;
            }
            read();
        }
        return all(beginning).size() >= count;
    }
    bool hasEndedWell() {
        return (process_.state() == QProcess::NotRunning || process_.waitForFinished(patience)) &&
               process_.exitStatus() == QProcess::NormalExit && process_.exitCode() == 0;
    }
    // What follows on the lines that begin so.
    QList<QByteArray> all(const QByteArray& beginning) const {
        QList<QByteArray> result;
        for (const QByteArray& line : lines_)
            if (line.startsWith(beginning + ' '))
                result += line.mid(beginning.size() + 1);
        return result;
    }

private:
    void read() {
        buffer_ += process_.readAllStandardOutput();
        while (buffer_.contains('\n')) {
            const qsizetype end = buffer_.indexOf('\n');
            lines_ += buffer_.first(end).trimmed();
            buffer_.remove(0, end + 1);
        }
    }

    QProcess process_;
    QByteArray buffer_;
    QList<QByteArray> lines_;
};

QByteArray typed(qsizetype count) {
    QByteArray result;
    for (qsizetype i = 0; i < count; ++i)
        result += static_cast<char>('a' + i % 26);
    return result;
}

// How long before the end the first letter was typed that is not among these.
qint64 lossOf(const App& app, qsizetype length) {
    const QList<QByteArray> letters = app.all("typed");
    const auto timeOf = [&](qsizetype letter) { return letters[letter].split(' ').last().toLongLong(); };
    const qint64 loss = length < letters.size() ? timeOf(letters.size() - 1) - timeOf(length) : 0;
    qInfo("lost: %lld of %lld letters, from the last %lld ms",
          static_cast<long long>(std::max<qsizetype>(letters.size() - length, 0)),
          static_cast<long long>(letters.size()), static_cast<long long>(loss));
    return loss;
}

struct Recovered {
    bool isOffered = false;
    QByteArray path, text;
};

} // namespace

// Kills the real app and starts it again.
class CrashTest : public WindowTest {
    Q_OBJECT

    // A file with one paragraph, by the real writer.
    static QString putFile(const QTemporaryDir& folder) {
        const FileTools tools;
        const Document document = text({QString(original).toStdU16String()});
        const QString path = folder.filePath("a.docx");
        const auto writer = [&](ByteSink& sink, const CancelToken& cancel) {
            return tools.write(document, {}, sink, cancel);
        };
        return writePrivateFile(path, writer, {}).ok() ? path : QString();
    }
    static QByteArray contentOf(const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static QStringList kept(const QTemporaryDir& folder) {
        return QDir(folder.filePath("recovery")).entryList(QDir::Files | QDir::Hidden);
    }
    // Starts it again, which opens what is offered and gives it up.
    // `opens`: the system asks for this file meanwhile.
    static void startAgain(const QTemporaryDir& folder, Recovered& result, const QString& opens = {}) {
        App again(folder.path(), {{"DE_CRASH_DO", "recover"}, {"DE_CRASH_OPENS", opens}});
        QVERIFY(again.hasEndedWell());
        again.waitFor("text");
        result.isOffered = again.all("nothing").isEmpty();
        if (result.isOffered) {
            QCOMPARE(again.all("text").size(), 1);
            result.path = again.all("path").value(0);
            result.text = again.all("text").constFirst();
        }
        QCOMPARE(kept(folder), QStringList());
    }

private slots:
    void whatWasTypedIsThereButForTheLastMoments_data() {
        QTest::addColumn<bool>("isFile");
        QTest::newRow("a file") << true;
        QTest::newRow("a new document") << false;
    }
    void whatWasTypedIsThereButForTheLastMoments() {
        QFETCH(const bool, isFile);
        const QTemporaryDir folder;
        const QString path = isFile ? putFile(folder) : QString();
        const QByteArray before = isFile ? contentOf(path) : QByteArray();
        App app(folder.path(), {}, isFile ? QStringList(path) : QStringList());
        QVERIFY(app.waitFor("writing", 3));
        const qsizetype soFar = app.all("typed").size();
        QVERIFY(app.waitFor("typed", soFar + 5));
        app.kill();

        Recovered recovered;
        startAgain(folder, recovered, path);
        QVERIFY(recovered.isOffered);
        QCOMPARE(QString::fromUtf8(recovered.path), path);
        const QByteArray rest = isFile ? original : "";
        const qsizetype length = recovered.text.size() - rest.size();
        QCOMPARE(recovered.text, typed(length) + rest); // nothing wrong in between
        // When a copy begins, the one before is complete.
        const QList<QByteArray> copies = app.all("writing");
        QVERIFY(recovered.text.size() >= copies[copies.size() - 2].toLongLong());
        QVERIFY(length <= app.all("typed").size() + 1); // one can be typed and not yet told
        QVERIFY(lossOf(app, length) < mostLoss());
        if (isFile)
            QCOMPARE(contentOf(path), before);
    }

    void aCrashDuringACopyLeavesOneThatIsComplete_data() {
        QTest::addColumn<QString>("holds");
        QTest::addColumn<int>("at");
        QTest::addColumn<int>("copy"); // that is there afterwards
        QTest::newRow("while the document is written") << "writing" << 3 << 2;
        QTest::newRow("before the document takes its place") << ".docx" << 3 << 2;
        QTest::newRow("before the note takes its place") << ".json" << 3 << 3;
        QTest::newRow("before the first note takes its place") << ".json" << 1 << 1;
        QTest::newRow("before the first document takes its place") << ".docx" << 1 << 0;
        QTest::newRow("while the first document is written") << "writing" << 1 << 0;
    }
    void aCrashDuringACopyLeavesOneThatIsComplete() {
        QFETCH(const QString, holds);
        QFETCH(const int, at);
        QFETCH(const int, copy);
        const QTemporaryDir folder;
        const QString path = putFile(folder);
        const QByteArray before = contentOf(path);
        App app(folder.path(), {{"DE_CRASH_HOLDS", holds}, {"DE_CRASH_AT", QString::number(at)}}, {path});
        QVERIFY(app.waitFor("held"));
        app.kill();

        Recovered recovered;
        startAgain(folder, recovered);
        QCOMPARE(recovered.isOffered, copy > 0);
        QCOMPARE(contentOf(path), before);
        if (copy == 0)
            return;
        const qsizetype length = app.all("writing")[copy - 1].toLongLong() - QByteArray(original).size();
        QCOMPARE(recovered.text, typed(length) + original);
        QVERIFY(lossOf(app, length) < mostLoss()); // the most that can be lost: an interval and one write
        // Without its first note, nobody knows whose document it is.
        QCOMPARE(QString::fromUtf8(recovered.path), at == 1 ? QString() : path);
    }

    // The new file is complete beside the old one, and only the step is missing that puts it there.
    void aCrashDuringASaveLeavesTheFileAsItWas() {
        const QTemporaryDir folder;
        const QString path = putFile(folder);
        const QByteArray before = contentOf(path);
        QVERIFY(!before.isEmpty());
        App app(folder.path(), {{"DE_CRASH_DO", "save"}}, {path});
        QVERIFY(app.waitFor("held"));
        app.kill();
        QCOMPARE(contentOf(path), before);
        qInfo("beside it: %s",
              qPrintable(QDir(folder.path()).entryList({"a.docx?*"}, QDir::Files).join(' ')));

        Recovered recovered;
        startAgain(folder, recovered);
        QVERIFY(recovered.isOffered); // what was typed is not lost either
        QCOMPARE(recovered.text, typed(recovered.text.size() - QByteArray(original).size()) + original);
        QVERIFY(recovered.text.size() > QByteArray(original).size());
        QCOMPARE(contentOf(path), before);
    }

    void onlyOldRemainsOfSavesGoAtTheStart() {
        const QTemporaryDir folder;
        QVERIFY(QDir(folder.path()).mkdir("writing"));
        const auto put = [&](const QString& name, int hours) {
            QFile file(folder.filePath("writing/" + name));
            return file.open(QIODevice::WriteOnly) && file.write("x") == 1 && file.flush() &&
                   file.setFileTime(QDateTime::currentDateTimeUtc().addSecs(-3600 * qint64{hours}),
                                    QFileDevice::FileModificationTime);
        };
        QVERIFY(put("writing-old", 25) && put("writing-new", 23) && put("notes-old", 48));
        App app(folder.path(), {{"DE_CRASH_DO", "recover"}});
        QVERIFY(app.hasEndedWell());
        QCOMPARE(QDir(folder.filePath("writing")).entryList(QDir::Files),
                 QStringList({"notes-old", "writing-new"}));
    }

    void whatARunningAppHasOpenIsNotOffered() {
        const QTemporaryDir folder;
        App app(folder.path(), {});
        QVERIFY(app.waitFor("writing", 3));
        {
            App other(folder.path(), {{"DE_CRASH_DO", "recover"}});
            QVERIFY(other.hasEndedWell());
            QVERIFY(other.waitFor("nothing"));
        }
        app.kill();
        Recovered recovered;
        startAgain(folder, recovered);
        QVERIFY(recovered.isOffered);
    }
};

QTEST_MAIN(CrashTest)
#include "crash_test.moc"
