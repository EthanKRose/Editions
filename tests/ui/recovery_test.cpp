#include "app/message_bar.h"
#include "app/recovery_entry.h"
#include "ui/controls.h"
#include "ui/fake_files.h"

#include <QAccessible>
#include <QDateTime>
#include <QElapsedTimer>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>

using namespace de;
using namespace de::test;

namespace {

constexpr int patience = 20'000;
constexpr const char* listName = "Documents that were not saved";

// What the test decides about each write of a document, whether a save or a copy for recovery.
struct Writes {
    std::atomic<int> begun = 0, ended = 0;
    std::atomic<int> held = 0;           // the number of the one that waits, from 1
    std::atomic<bool> isDeaf = false;    // and does not look whether it should stop
    std::atomic<bool> isFailing = false; // the copies for recovery, all of them
    // All of one kind wait.
    std::atomic<bool> areSavesHeld = false, areCopiesHeld = false;
};

FileTools toolsOf(const FakeFiles& files, const std::shared_ptr<Writes>& writes = {}, int delay = 20) {
    FileTools result = files.tools();
    result.autosaveDelay = std::chrono::milliseconds{delay};
    if (writes)
        result.write = [write = result.write, writes](const Document& document, const ExportContext& context,
                                                      ByteSink& sink,
                                                      const CancelToken& cancel) -> Result<LossReport> {
            const auto end = qScopeGuard([&] { ++writes->ended; });
            const int number = ++writes->begun;
            const bool isCopy = context.title.empty();
            while ((isCopy ? writes->areCopiesHeld : writes->areSavesHeld) && !cancel.stop_requested())
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            while (writes->held == number && (writes->isDeaf || !cancel.stop_requested()))
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            if (writes->isFailing && isCopy)
                return Error{ErrorCode::InvalidArgument, "there is not enough room on the disk", {}};
            return write(document, context, sink, cancel);
        };
    return result;
}

QStringList kept(const FakeFiles& files, const char* ending = "*") {
    return QDir(files.path("recovery")).entryList({ending}, QDir::Files);
}
QByteArray keptText(const FakeFiles& files) {
    const QStringList names = kept(files, "*.docx");
    return names.size() == 1 ? files.contentOf("recovery/" + names.constFirst()) : QByteArray();
}
MessageBar& barOf(MainWindow& window, const char* name) { return field<MessageBar>(window, name); }
bool isModified(MainWindow& window) { return window.session().editor().isModified(); }
void use(MainWindow& window, const char* id) {
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    press(window, id);
}
QString discardText() {
    return QMessageBox(QMessageBox::NoIcon, "", "", QMessageBox::Discard)
        .button(QMessageBox::Discard)
        ->text()
        .remove(QChar('&'));
}
bool closes(MainWindow& window) {
    const QPointer<MainWindow> closing = &window; // it may delete itself
    window.close();
    return QTest::qWaitFor([&] { return !closing || !closing->isVisible(); }, patience);
}

FileStamp stampOf(const QString& path) {
    auto source = FileSource::open(path, 1'000'000);
    if (!source)
        qFatal("no file");
    return source.value()->stamp({}).value();
}
FileWriter writing(QByteArray bytes, LossReport report = {}) {
    return [bytes = std::move(bytes), report = std::move(report)](ByteSink& sink,
                                                                  const CancelToken&) -> Result<LossReport> {
        if (const auto done = sink.write(std::as_bytes(std::span(bytes))); !done)
            return done.error();
        return report;
    };
}
LossItem lostItem(const char16_t* name) {
    return {LossSeverity::Lost, LossCode::UnknownElement, name, 1, std::nullopt};
}
// As an app leaves it that was killed: nobody holds it.
void leave(const FakeFiles& files, const QByteArray& bytes, const FileState& file = {},
           const LossReport& report = {}) {
    RecoveryEntry entry(files.path("recovery"));
    QVERIFY(entry.write(writing(bytes, report), file, {}).ok());
}
QStringList linesOf(QDialog& dialog) {
    const auto& list = field<QListWidget>(dialog, listName);
    QStringList result;
    for (int i = 0; i < list.count(); ++i)
        result += list.item(i)->text();
    return result;
}
// Selects the line that begins so, and presses the button.
void decide(QDialog& dialog, const QString& name, const char* button) {
    auto& list = field<QListWidget>(dialog, listName);
    const auto found = list.findItems(name, Qt::MatchStartsWith);
    QVERIFY(!found.isEmpty());
    list.setCurrentItem(found.constFirst());
    click(dialog, button);
}

} // namespace

class RecoveryTest : public WindowTest {
    Q_OBJECT

private slots:
    void cleanup() {
        closeOthers();
        for (const QString& each : recentFiles())
            removeRecentFile(each);
    }

    // ---- The files ----

    // The others here set their own.
    void theAppKeepsACopyEvery15SecondsInAFolderOfItsOwn() {
        const FileTools tools;
        QCOMPARE(tools.autosaveDelay, std::chrono::milliseconds{15'000});
        QVERIFY(QDir::isAbsolutePath(tools.recoveryFolder));
        QVERIFY(tools.recoveryFolder.endsWith("/recovery"));
        QVERIFY(tools.recoveryFolder != tools.ownFolder);
    }

    void anEntryKeepsWhatTheDocumentDoesNotSay() {
        const FakeFiles files;
        FileState file{files.path("a.docx"),
                       FileStamp{12, 1'700'000'000'123, QByteArray(32, '\x9c')},
                       true,
                       {lostItem(u"chart")},
                       {lostItem(u"old")}};
        LossReport report;
        report.add(LossSeverity::Lost, LossCode::UnknownElement, u"digital-signature");
        report.add(LossSeverity::Lost, LossCode::UnknownElement, u"old");
        report.add(LossSeverity::Approximated, LossCode::Repaired, u"table");
        {
            RecoveryEntry entry(files.path("recovery"));
            QVERIFY(entry.write(writing("one", report), file, {}).ok());
            QVERIFY(RecoveryEntry::findAll(files.path("recovery")).empty()); // it is in use
            QCOMPARE(kept(files).size(), 3);
        }
        const auto found = RecoveryEntry::findAll(files.path("recovery"));
        QCOMPARE(found.size(), std::size_t{1});
        const FileState& read = found.front()->file();
        QCOMPARE(read.path, file.path);
        QVERIFY(read.stamp == file.stamp);
        QVERIFY(read.isPartial);
        QVERIFY(read.acceptedLosses == file.acceptedLosses);
        QVERIFY(read.missing == (std::vector{lostItem(u"old"), lostItem(u"digital-signature")}));
        QVERIFY(found.front()->belongsTo(QCryptographicHash::hash("one", QCryptographicHash::Sha256)));
        QVERIFY(std::abs(found.front()->time().secsTo(QDateTime::currentDateTime())) < 600);
        QVERIFY(RecoveryEntry::findAll(files.path("recovery")).empty()); // now this one holds it
        QVERIFY(found.front()->remove());
        QVERIFY(kept(files).isEmpty());
    }

    void theDocumentIsFoundWhateverHasHappenedToTheNote_data() {
        QTest::addColumn<QString>("what");
        for (const char* what : {"new document, old note", "damaged note", "no note", "empty lock"})
            QTest::newRow(what) << what;
    }
    void theDocumentIsFoundWhateverHasHappenedToTheNote() {
        QFETCH(QString, what);
        const FakeFiles files;
        leave(files, "one", {files.path("a.docx"), {}, false, {}, {}});
        const QString base = "recovery/" + kept(files, "*.docx").constFirst().chopped(5);
        const bool isOld = what.startsWith("new");
        if (isOld)
            files.put(base + ".docx", "two");
        else if (what == "damaged note")
            files.put(base + ".json", "{\"path\":");
        else if (what == "no note")
            QVERIFY(QFile::remove(files.path(base + ".json")));
        else
            files.put(base + ".lock", ""); // the power went before the disk had it
        const auto found = RecoveryEntry::findAll(files.path("recovery"));
        QCOMPARE(found.size(), std::size_t{1});
        QCOMPARE(found.front()->file().path,
                 isOld || what == "empty lock" ? files.path("a.docx") : QString());
        QCOMPARE(found.front()->belongsTo(QCryptographicHash::hash("one", QCryptographicHash::Sha256)),
                 what != "damaged note" && what != "no note");
        QVERIFY(!found.front()->belongsTo(QCryptographicHash::hash("two", QCryptographicHash::Sha256)));
    }

    void remainsWithoutADocumentAreDeletedAndNothingElse() {
        const FakeFiles files;
        leave(files, "one");
        const QString base = "recovery/11111111-2222-4333-8444-555555555555";
        files.put(base + ".docx.AbCdEf", "half");
        files.put(base + ".json", "{}");
        files.put("recovery/notes.txt", "theirs");
        QCOMPARE(RecoveryEntry::findAll(files.path("recovery")).size(), std::size_t{1});
        QCOMPARE(kept(files).size(), 3); // two of the entry
        QVERIFY(kept(files).contains("notes.txt"));
    }

#ifdef Q_OS_UNIX
    // Opening a pipe would wait for ever, and the app would not start.
    void onlyRealFilesAreRead() {
        const FakeFiles files;
        leave(files, "one");
        const QString note = files.path("recovery/" + kept(files, "*.json").constFirst());
        QVERIFY(QFile::remove(note));
        QCOMPARE(mkfifo(QFile::encodeName(note).constData(), 0600), 0);
        QVERIFY(QDir().mkpath(files.path("recovery/11111111-2222-4333-8444-555555555555.docx")));
        files.put("recovery/11111111-2222-4333-8444-555555555555.json", "{}");
        const auto found = RecoveryEntry::findAll(files.path("recovery"));
        QCOMPARE(found.size(), std::size_t{1});
        QVERIFY(found.front()->file().path.isEmpty());
    }
#endif

    // ---- Autosave ----

    void aChangedDocumentIsKeptAndItsFileIsNotTouched() {
        const FakeFiles files;
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files));
        QVERIFY(isReady(window));
        const QString path = files.put("a.docx", "theirs");
        window.session().file() = {path, stampOf(path), false, {}, {}};
        type(window, "X");
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXmine"), patience);
        type(window, "Y");
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXYmine"), patience);
        QTRY_COMPARE(kept(files).size(), 3); // no second entry
        QCOMPARE(files.contentOf("a.docx"), QByteArray("theirs"));
        QVERIFY(isModified(window));
    }

    void nothingIsKeptBeforeItsTimeOrWithoutAChange() {
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        MainWindow idle(text({u"mine"}), fakeTools(), toolsOf(files, writes));
        QVERIFY(isReady(idle));
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes, 3'600'000));
        QVERIFY(isReady(window));
        type(window, "X");
        QTest::qWait(100);
        QCOMPARE(writes->begun, 0);
        QVERIFY(kept(files).isEmpty());
    }

    void typingWithoutAPauseDoesNotPutItOff() {
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes, 200));
        QVERIFY(isReady(window));
        QVERIFY(QTest::qWaitFor(
            [&] { // looks again after about 10 ms
                type(window, "X");
                return writes->ended >= 2;
            },
            patience));
    }

    // Of the tests: a worker that still writes would make the folder again, or be warned that it is gone.
    void noCopyIsWrittenAnyMoreWhenTheFolderOfATestGoes() {
        const auto writes = std::make_shared<Writes>();
        for (const bool isOnTheHeap : {false, true}) {
            writes->begun = writes->ended = 0;
            writes->held = 1;
            QString folder;
            {
                const FakeFiles files;
                folder = files.directory.path();
                MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes));
                auto* other = new MainWindow(text({u"mine"}), fakeTools(), toolsOf(files, writes));
                other->setAttribute(Qt::WA_DeleteOnClose);
                MainWindow& typing = isOnTheHeap ? *other : window;
                QVERIFY(isReady(typing));
                type(typing, "X");
                QTRY_COMPARE_WITH_TIMEOUT(writes->begun, 1, patience);
            }
            QCOMPARE(writes->ended, 1);
            QVERIFY(!QFileInfo::exists(folder));
        }
    }

    void aSaveEndsTheCopyUnlessThereAreLaterChanges() {
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes));
        QVERIFY(isReady(window));
        window.session().file().path = files.path("a.docx");
        type(window, "X");
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXmine"), patience);
        QTRY_VERIFY(kept(files, "*.json").size() == 1);
        use(window, "save");
        QTRY_VERIFY_WITH_TIMEOUT(!isModified(window), patience);
        QTRY_VERIFY_WITH_TIMEOUT(kept(files).isEmpty(), patience);

        writes->held = writes->begun + 1; // the save, while the copies go on
        use(window, "save");
        QTRY_VERIFY(writes->begun == writes->held);
        type(window, "Y");
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXYmine"), patience);
        QTRY_COMPARE(kept(files, "*.json").size(), 1);
        writes->held = 0;
        QTRY_COMPARE_WITH_TIMEOUT(window.session().file().stamp.has_value(), true, patience);
        QTRY_VERIFY_WITH_TIMEOUT(actionOf(window, "exportPdf")->isEnabled(), patience);
        QCOMPARE(keptText(files), QByteArray("TEST\nXYmine"));
        // It knows the file as it is now.
        const FileStamp now = stampOf(files.path("a.docx"));
        QTRY_VERIFY_WITH_TIMEOUT(
            files.contentOf("recovery/" + kept(files, "*.json").value(0)).contains(now.hash.toHex()),
            patience);
    }

    void aCopyThatIsOlderThanTheSaveGoesAlsoIfLaterOnesFail() {
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes));
        QVERIFY(isReady(window));
        window.session().file().path = files.path("a.docx");
        type(window, "X");
        QTRY_COMPARE_WITH_TIMEOUT(kept(files, "*.json").size(), 1, patience);
        writes->isFailing = true;
        writes->areSavesHeld = true;
        type(window, "Y");
        use(window, "save");
        type(window, "Z");
        const int before = writes->begun;
        QTRY_VERIFY_WITH_TIMEOUT(writes->begun >= before + 3, patience);
        QCOMPARE(keptText(files), QByteArray("TEST\nXmine"));
        writes->areSavesHeld = false;
        QTRY_COMPARE_WITH_TIMEOUT(files.contentOf("a.docx"), QByteArray("TEST\nXYmine"), patience);
        QTRY_VERIFY_WITH_TIMEOUT(kept(files, "*.docx").isEmpty(), patience);
    }

    void aCopyBelongsToTheNewFileAsSoonAsThatIsSaved_data() {
        QTest::addColumn<bool>("isWriting");
        QTest::newRow("no copy is being written") << false;
        QTest::newRow("a copy is being written") << true;
    }
    void aCopyBelongsToTheNewFileAsSoonAsThatIsSaved() {
        QFETCH(const bool, isWriting);
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes));
        QVERIFY(isReady(window));
        const auto note = [&] { return files.contentOf("recovery/" + kept(files, "*.json").value(0)); };
        const QString path = files.put("a.docx", "TEST\nmine");
        window.session().file() = {path, stampOf(path), false, {}, {}};
        writes->areSavesHeld = true;
        type(window, "X");
        Answers answers;
        answers.choose(files.path("b.docx"));
        use(window, "saveAs");
        type(window, "Y");
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXYmine"), patience);
        QTRY_VERIFY_WITH_TIMEOUT(note().contains("a.docx") && writes->ended == writes->begun - 1, patience);
        writes->areCopiesHeld = true;
        if (isWriting) {
            const int before = writes->begun;
            type(window, "Z");
            QTRY_COMPARE_WITH_TIMEOUT(writes->begun, before + 1, patience);
        }
        writes->areSavesHeld = false;
        // The next copy is not there yet. A crash now must not lead to a.docx.
        QTRY_VERIFY_WITH_TIMEOUT(note().contains("b.docx"), patience);
        QCOMPARE(keptText(files), QByteArray("TEST\nXYmine"));
        QVERIFY(answers.areDone());
        QVERIFY(!barOf(window, "Copy for recovery").isVisible());
        writes->areCopiesHeld = false;
    }

    void aCopyThatASaveHasStoppedIsMadeAgain() {
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes));
        QVERIFY(isReady(window));
        window.session().file().path = files.path("a.docx");
        writes->areSavesHeld = true;
        type(window, "X");
        use(window, "save");
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXmine"), patience);
        QTRY_COMPARE_WITH_TIMEOUT(writes->ended, 1, patience);
        writes->areCopiesHeld = true;
        type(window, "Y");
        QTRY_COMPARE_WITH_TIMEOUT(writes->begun, 3, patience);
        writes->areSavesHeld = false;
        QTRY_COMPARE_WITH_TIMEOUT(files.contentOf("a.docx"), QByteArray("TEST\nXmine"), patience);
        writes->areCopiesHeld = false;
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXYmine"), patience);
    }

    void aCopyThatTakesLongDoesNotPutOffTheNextOne() {
        const FakeFiles files;
        constexpr int interval = 2'000;
        FileTools tools = toolsOf(files, {}, interval);
        struct Times {
            std::atomic<int> begun = 0;
            std::atomic<qint64> firstEnded = 0, secondBegun = 0;
        };
        const auto times = std::make_shared<Times>();
        QElapsedTimer clock;
        clock.start();
        tools.write = [write = tools.write, times, clock](const Document& document,
                                                          const ExportContext& context, ByteSink& sink,
                                                          const CancelToken& cancel) {
            const qint64 begin = clock.elapsed();
            if (++times->begun == 2)
                times->secondBegun = begin;
            while (times->begun == 1 && clock.elapsed() < begin + interval && !cancel.stop_requested())
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            if (times->begun == 1)
                times->firstEnded = clock.elapsed();
            return write(document, context, sink, cancel);
        };
        MainWindow window(text({u"mine"}), fakeTools(), tools);
        QVERIFY(isReady(window));
        type(window, "X");
        QTRY_COMPARE_WITH_TIMEOUT(times->begun, 1, patience);
        type(window, "Y");
        QTRY_COMPARE_WITH_TIMEOUT(times->begun, 2, patience);
        const qint64 pause = times->secondBegun - times->firstEnded;
        QVERIFY2(pause < interval * 3 / 4, qPrintable(QString::number(pause)));
    }

    void aCopyThatCouldNotBeOpenedAgainIsAFailure() {
        const FakeFiles files;
        FileTools tools = toolsOf(files);
        tools.limits.docxFile = 11;
        MainWindow window(text({u"mine"}), fakeTools(), tools);
        QVERIFY(isReady(window));
        const MessageBar& bar = barOf(window, "Copy for recovery");
        type(window, "X");
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXmine"), patience); // 10 bytes
        type(window, "YZ");
        QTRY_VERIFY_WITH_TIMEOUT(bar.isVisible(), patience);
        QVERIFY2(bar.text().contains("at most 11 bytes"), qPrintable(bar.text()));
        QCOMPARE(keptText(files), QByteArray("TEST\nXmine")); // better than one that cannot be opened
    }

    void aSaveDoesNotWaitForACopyThatIsOlder() {
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        writes->held = 1;
        writes->isDeaf = true;
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes));
        QVERIFY(isReady(window));
        window.session().file().path = files.path("a.docx");
        type(window, "X");
        QTRY_COMPARE_WITH_TIMEOUT(writes->begun, 1, patience);
        use(window, "save");
        QTRY_VERIFY_WITH_TIMEOUT(!isModified(window), patience);
        QCOMPARE(files.contentOf("a.docx"), QByteArray("TEST\nXmine"));
        QCOMPARE(writes->ended, 1); // only the save
        writes->held = 0;
        QTRY_COMPARE_WITH_TIMEOUT(writes->ended, 2, patience);
        QTRY_VERIFY_WITH_TIMEOUT(kept(files).isEmpty(), patience);
    }

    void closingDoesNotWaitForACopyAndGivesItUp() {
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        writes->held = 2;
        writes->isDeaf = true;
        auto* window = new MainWindow(text({u"mine"}), fakeTools(), toolsOf(files, writes));
        window->setAttribute(Qt::WA_DeleteOnClose);
        QVERIFY(isReady(*window));
        type(*window, "X");
        QTRY_VERIFY_WITH_TIMEOUT(kept(files, "*.json").size() == 1, patience);
        type(*window, "Y");
        QTRY_COMPARE_WITH_TIMEOUT(writes->begun, 2, patience);
        Answers answers;
        answers.press(discardText());
        const QPointer<MainWindow> closing = window;
        QVERIFY(closes(*window));
        QTRY_VERIFY(!closing);
        QCOMPARE(writes->ended, 1);
        writes->held = 0;
        QTRY_VERIFY_WITH_TIMEOUT(kept(files).isEmpty(), patience);
        QVERIFY(answers.areDone());
    }

    // The document has taken its place already when the user needs it no more.
    void aCopyThatEndsLateLeavesNothingToOffer_data() {
        QTest::addColumn<bool>("isSave");
        QTest::addColumn<bool>("doesAppEnd");
        QTest::newRow("saved") << true << false;
        QTest::newRow("given up") << false << false;
        QTest::newRow("saved and closed, the app ends") << true << true;
        QTest::newRow("given up, the app ends") << false << true;
    }
    void aCopyThatEndsLateLeavesNothingToOffer() {
        QFETCH(const bool, isSave);
        QFETCH(const bool, doesAppEnd);
        const FakeFiles files;
        FileTools tools = toolsOf(files);
        struct Hold {
            std::atomic<bool> isOn = true, isReached = false;
        };
        const auto hold = std::make_shared<Hold>();
        tools.beforeRecoveryRename = [hold](const QString& path) {
            hold->isReached = hold->isReached || path.endsWith(".json");
            while (hold->isReached && hold->isOn)
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
        };
        const auto release = qScopeGuard([&] { hold->isOn = false; }); // if a check fails
        auto* window = new MainWindow(text({u"mine"}), fakeTools(), tools);
        window->setAttribute(Qt::WA_DeleteOnClose);
        QVERIFY(isReady(*window));
        window->session().file().path = files.path("a.docx");
        type(*window, "X");
        QTRY_VERIFY_WITH_TIMEOUT(hold->isReached, patience);
        QCOMPARE(keptText(files), QByteArray("TEST\nXmine"));
        Answers answers;
        if (isSave) {
            use(*window, "save");
            QTRY_VERIFY_WITH_TIMEOUT(!isModified(*window), patience);
        } else {
            answers.press(discardText());
        }
        if (!isSave || doesAppEnd) {
            const QPointer<MainWindow> closing = window;
            QVERIFY(closes(*window));
            QTRY_VERIFY(!closing);
        }
        QVERIFY(answers.areDone());
        hold->isOn = false;
        if (doesAppEnd) { // without another event
            qDeleteAll(qApp->findChildren<Autosave*>(Qt::FindDirectChildrenOnly));
            QCOMPARE(kept(files), QStringList());
        }
        QTRY_COMPARE_WITH_TIMEOUT(kept(files), QStringList(), patience);
    }

    void undoingAllChangesEndsTheCopy() {
        const FakeFiles files;
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files));
        QVERIFY(isReady(window));
        type(window, "X");
        QTRY_VERIFY_WITH_TIMEOUT(kept(files, "*.json").size() == 1, patience);
        use(window, "undo");
        QVERIFY(!isModified(window));
        QTRY_VERIFY_WITH_TIMEOUT(kept(files).isEmpty(), patience);
    }

    void aWindowThatGoesWithoutClosingLeavesTheCopy() {
        const FakeFiles files;
        {
            MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files));
            QVERIFY(isReady(window));
            type(window, "X");
            QTRY_VERIFY_WITH_TIMEOUT(kept(files, "*.json").size() == 1, patience);
        }
        QTRY_COMPARE_WITH_TIMEOUT(RecoveryEntry::findAll(files.path("recovery")).size(), std::size_t{1},
                                  patience);
    }

    void aFailureStaysOnTheScreenUntilItWorksAgain() {
        const FakeFiles files;
        const auto writes = std::make_shared<Writes>();
        writes->isFailing = true;
        MainWindow window(text({u"mine"}), fakeTools(), toolsOf(files, writes));
        QVERIFY(isReady(window));
        MessageBar& bar = barOf(window, "Copy for recovery");
        QVERIFY(!bar.isVisible());
        type(window, "X");
        QTRY_VERIFY_WITH_TIMEOUT(bar.isVisible(), patience);
        QVERIFY2(bar.text().contains("there is not enough room on the disk"), qPrintable(bar.text()));
        const int before = writes->ended;
        QTRY_VERIFY_WITH_TIMEOUT(writes->ended >= before + 2, patience); // it goes on trying by itself
        QVERIFY(bar.isVisible());
        writes->isFailing = false;
        QTRY_VERIFY_WITH_TIMEOUT(!bar.isVisible(), patience);
        QCOMPARE(keptText(files), QByteArray("TEST\nXmine"));

        writes->isFailing = true;
        type(window, "Y");
        QTRY_VERIFY_WITH_TIMEOUT(bar.isVisible(), patience);
        click(bar, "Close");
        const int closed = writes->ended;
        QTRY_VERIFY_WITH_TIMEOUT(writes->ended >= closed + 2, patience);
        QVERIFY(!bar.isVisible()); // not again and again
    }

    // ---- At the next start ----

    void aRecoveredDocumentIsUnsavedAndKnowsItsFile() {
        const FakeFiles files;
        const QString path = files.put("a.docx", "TEST\nold");
        LossReport report;
        report.add(LossSeverity::Lost, LossCode::UnknownElement, u"digital-signature");
        leave(files, "TEST\nnew", {path, stampOf(path), true, {}, {}}, report);
        files.put("a.docx", "theirs, longer"); // after the crash
        QPointer<MainWindow> start = new MainWindow(newDocument(), fakeTools(), toolsOf(files));
        start->setAttribute(Qt::WA_DeleteOnClose);
        QVERIFY(isReady(*start));
        Answers answers;
        answers.then([&](QDialog& dialog) {
            QCOMPARE(linesOf(dialog).size(), 1);
            QVERIFY(linesOf(dialog).constFirst().startsWith("a.docx, "));
            QVERIFY(linesOf(dialog).constFirst().contains(QDir::toNativeSeparators(files.directory.path())));
            decide(dialog, "a.docx", "Open");
        });
        start->offerRecovery();
        QVERIFY(answers.areDone());
        QTRY_VERIFY(!start); // it was new
        QCOMPARE(MainWindow::all().size(), 1);
        MainWindow& window = *MainWindow::all().constFirst();
        QCOMPARE(textOf(window), QString("new"));
        QVERIFY(isModified(window) && window.isWindowModified());
        QVERIFY(window.windowTitle().startsWith("a.docx[*]"));
        const QString notice = barOf(window, "About this file").text();
        QVERIFY2(notice.contains("not saved yet") && notice.contains("Missing here: 1 thing"),
                 qPrintable(notice));
        QCOMPARE(files.contentOf("a.docx"), QByteArray("theirs, longer"));

        // It is still kept, until it is saved, with the questions that the file needs.
        QCOMPARE(kept(files, "*.docx").size(), 1);
        type(window, "X");
        QTRY_COMPARE_WITH_TIMEOUT(keptText(files), QByteArray("TEST\nXnew"), patience);
        answers.press("Save"); // a part is missing
        answers.then([](QDialog& dialog) {
            QVERIFY(field<QListWidget>(dialog, "What the File Will Not Have")
                        .item(0)
                        ->text()
                        .contains("digital-signature"));
            click(dialog, "Save");
        });
        answers.press("Replace");
        use(window, "save");
        QTRY_VERIFY_WITH_TIMEOUT(!isModified(window), patience);
        QCOMPARE(files.contentOf("a.docx"), QByteArray("TEST\nXnew"));
        QTRY_VERIFY_WITH_TIMEOUT(kept(files).isEmpty(), patience);
        type(window, "Y");
        use(window, "save"); // nothing is asked again
        QTRY_VERIFY_WITH_TIMEOUT(!isModified(window), patience);
        QVERIFY(answers.areDone());
    }

    void severalOpenInSeveralWindowsByKeys() {
        const FakeFiles files;
        leave(files, "TEST\none");
        leave(files, "TEST\ntwo");
        leave(files, "TEST\nthree");
        MainWindow start(text({u"mine"}), fakeTools(), toolsOf(files));
        QVERIFY(isReady(start));
        type(start, "X"); // so it stays
        Answers answers;
        answers.then([&](QDialog& dialog) {
            const auto close = qScopeGuard([&] { dialog.close(); }); // if a check fails
            auto& list = field<QListWidget>(dialog, listName);
            QCOMPARE(list.count(), 3);
            QVERIFY(list.hasFocus());
            for (int left = 2; left >= 1; --left) {
                QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
                QTRY_COMPARE_WITH_TIMEOUT(list.count(), left, patience);
                QTRY_VERIFY(list.hasFocus());
            }
            for (int i = 0; i < 5; ++i) {
                QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
                if (QAccessible::queryAccessibleInterface(QApplication::focusWidget())
                        ->text(QAccessible::Name)
                        .remove(QChar('&')) == "Discard")
                    break;
            }
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Space); // the last one, so it closes
        });
        start.offerRecovery();
        QVERIFY(answers.areDone());
        QVERIFY(start.isVisible());
        QCOMPARE(MainWindow::all().size(), 3);
        for (MainWindow* each : MainWindow::all())
            QVERIFY(isModified(*each) && each->windowTitle().startsWith("Untitled"));
        QCOMPARE(kept(files, "*.lock").size() - (kept(files, "*.docx").size()), 0);
    }

    void closingTheQuestionKeepsAll() {
        const FakeFiles files;
        leave(files, "TEST\none");
        MainWindow start(newDocument(), fakeTools(), toolsOf(files));
        QVERIFY(isReady(start));
        for (int i = 0; i < 2; ++i) {
            Answers answers;
            answers.then([i](QDialog& dialog) {
                if (i == 0)
                    QTest::keyClick(&dialog, Qt::Key_Escape);
                else
                    click(dialog, "Decide Later");
            });
            start.offerRecovery();
            QVERIFY(answers.areDone());
            QCOMPARE(keptText(files), QByteArray("TEST\none"));
        }
        QVERIFY(start.isVisible());
        QCOMPARE(MainWindow::all().size(), 1);
    }

    void whatCannotBeReadStaysAndSaysSo() {
        const FakeFiles files;
        leave(files, "rubbish");
        MainWindow start(newDocument(), fakeTools(), toolsOf(files));
        QVERIFY(isReady(start));
        Answers answers;
        answers.then([](QDialog& dialog) {
            decide(dialog, "Untitled", "Open");
            QTRY_VERIFY_WITH_TIMEOUT(linesOf(dialog).constFirst().contains("the file is damaged"), patience);
            QVERIFY(dialog.isVisible());
            dialog.reject();
        });
        start.offerRecovery();
        QCOMPARE(keptText(files), QByteArray("rubbish"));
        answers.then([](QDialog& dialog) { decide(dialog, "Untitled", "Discard"); });
        start.offerRecovery();
        QVERIFY(kept(files).isEmpty());
        QVERIFY(answers.areDone());
        start.offerRecovery(); // nothing to ask
        QVERIFY(start.isVisible());
    }

    void givingUpARecoveredDocumentEndsIt() {
        const FakeFiles files;
        leave(files, "TEST\none");
        MainWindow start(newDocument(), fakeTools(), toolsOf(files));
        QVERIFY(isReady(start));
        Answers answers;
        answers.then([](QDialog& dialog) { decide(dialog, "Untitled", "Open"); }).press("Cancel");
        start.offerRecovery();
        QTRY_VERIFY(!start.isVisible());
        MainWindow& window = *MainWindow::all().constFirst();
        window.close();
        QTRY_VERIFY(answers.areEmpty());
        QCOMPARE(kept(files, "*.docx").size(), 1);
        answers.press(discardText());
        QTRY_VERIFY(!window.isHidden());
        QVERIFY(closes(window));
        QVERIFY(answers.areDone());
        QTRY_VERIFY_WITH_TIMEOUT(kept(files).isEmpty(), patience);
    }

    void aFileThatIsOpenAlreadyIsNotOpenTwice() {
        const FakeFiles files;
        const QString path = files.put("a.docx", "TEST\nold");
        leave(files, "TEST\nnew", {path, stampOf(path), false, {}, {}});
        MainWindow start(text({u"old"}), fakeTools(), toolsOf(files));
        start.session().file().path = path;
        QVERIFY(isReady(start));
        Answers answers;
        answers.then([](QDialog& dialog) { decide(dialog, "a.docx", "Open"); });
        start.offerRecovery();
        QVERIFY(answers.areDone());
        QCOMPARE(MainWindow::all().size(), 2);
        for (MainWindow* each : MainWindow::all())
            if (each != &start) {
                QCOMPARE(textOf(*each), QString("new"));
                QVERIFY(each->session().file().path.isEmpty());
            }
    }
};

QTEST_MAIN(RecoveryTest)
#include "recovery_test.moc"
