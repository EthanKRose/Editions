#include "app/file_tools.h"
#include "app/loss_texts.h"
#include "app/message_bar.h"
#include "app/paper.h"
#include "app/system_files.h"
#include "io/docx/opc_package.h"
#include "support/docx_file.h"
#include "support/pdf.h"
#include "support/pictures.h"
#include "ui/controls.h"
#include "ui/fake_files.h"

#include <QAccessible>
#include <QCheckBox>
#include <QDateTime>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileOpenEvent>
#include <QListWidget>
#include <QMimeData>
#include <QPageRanges>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <initializer_list>
#include <new>
#include <thread>

using namespace de;
using namespace de::test;

namespace {

constexpr int patience = 20'000;

MainWindow* newest(const MainWindow& window) {
    for (MainWindow* each : MainWindow::all())
        if (each != &window)
            return each;
    return nullptr;
}
bool waitForAnother(const MainWindow& window) {
    return QTest::qWaitFor([&] { return newest(window) != nullptr; }, patience);
}
MessageBar& barOf(MainWindow& window, const char* name) {
    MessageBar* bar = nullptr;
    for (MessageBar* each : window.findChildren<MessageBar*>())
        if (each->accessibleName() == name)
            bar = each;
    if (!bar)
        qFatal("no bar");
    return *bar;
}
QString noticeOf(MainWindow& window) {
    const MessageBar& bar = barOf(window, "About this file");
    return bar.isVisible() ? bar.text() : QString();
}
bool isWorking(MainWindow& window) { return barOf(window, "Work on files").isVisible(); }
bool isIdle(MainWindow& window) { return actionOf(window, "exportPdf")->isEnabled(); }
bool waitForSave(MainWindow& window) {
    return QTest::qWaitFor([&] { return isIdle(window); }, patience);
}
// Presses the keys of an action. The offscreen platform gives the focus back to no window.
void use(MainWindow& window, const char* id) {
    window.activateWindow();
    QCoreApplication::processEvents();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    press(window, id);
}
bool isModified(MainWindow& window) { return window.session().editor().isModified(); }
LossReport lost(std::initializer_list<const char16_t*> names) {
    LossReport report;
    for (const char16_t* name : names)
        report.add(LossSeverity::Lost, LossCode::UnknownElement, name);
    return report;
}
void drop(QWidget& onto, const QStringList& files) {
    QMimeData data;
    QList<QUrl> urls;
    for (const QString& each : files)
        urls += QUrl::fromLocalFile(each);
    data.setUrls(urls);
    const QPointF place = onto.rect().center();
    QDragEnterEvent enter(place, Qt::CopyAction, &data, Qt::LeftButton, {});
    QCoreApplication::sendEvent(&onto, &enter);
    QVERIFY(enter.isAccepted());
    QDropEvent event(place, Qt::CopyAction, &data, Qt::LeftButton, {});
    QCoreApplication::sendEvent(&onto, &event);
    QVERIFY(event.isAccepted());
}

// A window with a file of three words, that two further letters are typed into.
struct Edited {
    FakeFiles files;
    QString path = files.put("a.docx", "TEST\none two three");
    MainWindow start{newDocument(), fakeTools(), files.tools()};
    MainWindow* window = nullptr;

    bool open() {
        start.show();
        start.open(path, true);
        if (!waitForAnother(start))
            return false;
        window = newest(start);
        window->activateWindow();
        if (!isReady(*window) || !QTest::qWaitFor([&] { return !start.isVisible(); }, patience))
            return false;
        type(*window, "XY");
        return isModified(*window);
    }
    QByteArray content() const { return files.contentOf("a.docx"); }
};
// Closes it, whatever it has to ask or wait for first.
bool closes(MainWindow& window) {
    const QPointer<MainWindow> closing = &window; // it deletes itself
    window.close();
    return QTest::qWaitFor([&] { return !closing || !closing->isVisible(); }, patience);
}
// Whether Quit was not refused.
bool sendQuit() {
    QEvent quit(QEvent::Quit);
    QCoreApplication::sendEvent(qApp, &quit);
    return quit.isAccepted();
}
// Runs the app as main() does, with this in it. True if it ended by itself then, or while `isOver` was false.
bool quitsAfter(
    const std::function<void()>& act, const std::function<bool()>& isOver = [] { return false; }) {
    constexpr int stillRunning = 1;
    const SystemFiles system;
    QTimer::singleShot(0, qApp, act);
    QTimer guard;
    QElapsedTimer time;
    time.start();
    QObject::connect(&guard, &QTimer::timeout, qApp, [&] {
        if (isOver() || time.hasExpired(patience))
            QCoreApplication::exit(stillRunning);
    });
    guard.start(20);
    return QApplication::exec() != stillRunning;
}

constexpr const char* before = "TEST\none two three";
constexpr const char* after = "TEST\nXYone two three";

} // namespace

class FilesTest : public WindowTest {
    Q_OBJECT

private slots:
    void cleanup() {
        closeOthers();
        for (const QString& each : recentFiles())
            removeRecentFile(each);
    }

    // ---- Opening ----

    void aRealFileOpensInThePlaceOfABlankWindow() {
        MainWindow window;
        QVERIFY(isReady(window));
        window.open(QStringLiteral(DE_FIXTURE_DIR "/docx/garden.docx"), true);
        QVERIFY(waitForAnother(window));
        MainWindow& opened = *newest(window);
        QVERIFY(opened.windowTitle().startsWith("garden.docx[*]"));
        QVERIFY(textOf(opened).size() > 100);
        QVERIFY(!isModified(opened));
        QTRY_VERIFY(!window.isVisible());
    }

    void theDialogOpensSeveralFilesAndAWindowWithTextStays() {
        const FakeFiles files;
        MainWindow window(text({u"mine"}), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        for (const char* name : {"a.docx", "b.docx"}) {
            const QString path = files.put(name, QByteArray("TEST\n") + name);
            Answers answers;
            answers.choose(path);
            use(window, "open");
            QVERIFY(answers.areDone());
            QTRY_VERIFY(MainWindow::showing(path));
            QCOMPARE(textOf(*MainWindow::showing(path)), QString(name));
        }
        QVERIFY(window.isVisible());
        QCOMPARE(MainWindow::all().size(), 3);
    }

    void aFileIsOpenOnlyOnce() {
        const FakeFiles files;
        const QString path = files.put("a.docx", before);
        MainWindow window(text({u"mine"}), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        window.open(path, true);
        window.open(path, true);
        QVERIFY(waitForAnother(window));
        QTRY_VERIFY(!isWorking(window));
        window.activateWindow();
        window.open(files.directory.path() + "/own/../a.docx", true);
        QTRY_COMPARE(QApplication::activeWindow(), newest(window));
        QCOMPARE(MainWindow::all().size(), 2);
    }

    void theWindowCanBeUsedWhileAFileOpensAndStopEndsIt() {
        const FakeFiles files;
        files.fate->isHeld = true;
        MainWindow window(text({u"mine"}), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        window.open(files.put("a.docx", before), true);
        window.open(files.put("b.docx", before), true);
        QTRY_VERIFY(files.fate->hasBegun);
        type(window, "XY");
        QCOMPARE(textOf(window), QString("XYmine"));
        QTRY_VERIFY(isWorking(window));
        QCOMPARE(barOf(window, "Work on files").text(), QString("“a.docx” is being opened…"));
        click(barOf(window, "Work on files"), "Stop");
        QTRY_VERIFY(!isWorking(window));
        QVERIFY(window.canvas().hasFocus());
        QCOMPARE(MainWindow::all().size(), 1);
        // And one that closes does not wait for it.
        use(window, "undo");
        window.open(files.path("a.docx"), true);
        QVERIFY(window.close());
    }

    void theBarNamesWhatIsNotShownInPlainWords() {
        const FakeFiles files;
        const auto add = [&](LossCode code, const char16_t* name) {
            files.fate->report.add(LossSeverity::Preserved, code, name);
        };
        add(LossCode::NotShown, u"w:trackRevisions");
        add(LossCode::NotShown, u"w:lock");
        add(LossCode::UnknownElement, u"w:pict");
        for (int i = 0; i < 3; ++i)
            add(LossCode::NotShown, u"w:comment");
        add(LossCode::UnknownElement, u"w:drawing");
        add(LossCode::UnknownElement, u"x:other");
        MainWindow window(newDocument(), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        window.open(files.put("a.docx", before), true);
        QVERIFY(waitForAnother(window));
        MainWindow& opened = *newest(window);
        QVERIFY(isReady(opened));
        QCOMPARE(
            noticeOf(opened),
            QString("Track Changes is on in this file, but Editions does not mark what you change yet. This "
                    "file or a part of it is protected, but Editions lets you change it. This document "
                    "contains 6 things that can be kept but not edited."));
        QStringList lines;
        Answers answers;
        answers.then([&lines](QDialog& dialog) {
            const auto& list = field<QListWidget>(dialog, "About This File");
            for (int i = 0; i < list.count(); ++i)
                lines += list.item(i)->text();
            QTest::keyClick(&dialog, Qt::Key_Escape);
        });
        click(barOf(opened, "About this file"), "Details…");
        QVERIFY(answers.areDone());
        QCOMPARE(lines, QStringList({"Kept: The setting to track changes", "Kept: The lock of a form field",
                                     "Kept: A drawing, shape or text box, 2 times",
                                     "Kept: A comment, which is not shown yet, 3 times",
                                     "Kept: Content that Editions does not know (x:other)"}));
    }

    void theBarSaysWhatIsDifferentAndIsReachedByKeys() {
        const FakeFiles files;
        files.fate->report.add(LossSeverity::Preserved, LossCode::UnknownElement, u"w:object");
        files.fate->report.add(LossSeverity::Preserved, LossCode::UnknownElement, u"w:object");
        files.fate->report.add(LossSeverity::Approximated, LossCode::OutOfRange, u"w:sz");
        files.fate->isPartial = true;
        MainWindow window(newDocument(), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        window.open(files.put("a.docx", before), true);
        QVERIFY(waitForAnother(window));
        MainWindow& opened = *newest(window);
        QVERIFY(isReady(opened));
        QCOMPARE(
            noticeOf(opened),
            QString("A part of the file is damaged, so something is missing here. The file itself is as it "
                    "was. This document contains 2 things that can be kept but not edited. Changed while "
                    "opening: 1 thing."));

        use(opened, "goToToolbar");
        const auto isDetails = [] {
            const auto* button = qobject_cast<QPushButton*>(QApplication::focusWidget());
            return button && button->text() == "Details…";
        };
        for (int i = 0; i < 60 && !isDetails(); ++i)
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        QVERIFY(isDetails());
        QStringList lines;
        Answers answers;
        answers.then([&lines](QDialog& dialog) {
            const auto& list = field<QListWidget>(dialog, "About This File");
            for (int i = 0; i < list.count(); ++i)
                lines += list.item(i)->text();
            QTest::keyClick(&dialog, Qt::Key_Escape);
        });
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Space);
        QVERIFY(answers.areDone());
        QCOMPARE(lines, QStringList({"Kept: An embedded object, 2 times",
                                     "Changed: A number that is too small or too large (w:sz)"}));
        opened.activateWindow();
        click(barOf(opened, "About this file"), "Close");
        QCOMPARE(noticeOf(opened), QString());
        QTRY_VERIFY(opened.canvas().hasFocus());
    }

    void aTemplateOpensAsANewDocument() {
        const FakeFiles files;
        files.fate->isTemplate = true;
        MainWindow window(newDocument(), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        window.open(files.put("letter.dotx", before), true);
        QVERIFY(waitForAnother(window));
        MainWindow& opened = *newest(window);
        QVERIFY(opened.windowTitle().startsWith("Untitled"));
        QVERIFY(opened.session().file().path.isEmpty());
        QVERIFY(noticeOf(opened).contains("template"));
    }

    void whatCannotBeOpenedSaysWhy_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<QString>("expected");
        QTest::addRow("password") << "a.docx" << QByteArray::fromHex("D0CF11E0A1B11AE100000000")
                                  << "protected with a password";
        QTest::addRow("damaged") << "a.docx" << QByteArray("PK\x03\x04half") << "damaged or not complete";
        QTest::addRow("no document") << "a.docx" << QByteArray("hello") << "not a Word document";
        QTest::addRow("unknown") << "a.xyz" << QByteArray("hel\0lo", 6) << "it is not a text file";
        QTest::addRow("no RTF") << "a.rtf" << QByteArray("{hello}") << "this is no RTF file";
        QTest::addRow("too large") << "a.docx" << QByteArray(200, 'x') << "larger than Editions can open";
        QTest::addRow("gone") << "" << QByteArray() << "does not exist";
    }
    void whatCannotBeOpenedSaysWhy() {
        QFETCH(const QString, name);
        QFETCH(const QByteArray, content);
        QFETCH(const QString, expected);
        const FakeFiles files;
        FileTools real;
        real.limits.docxFile = 100;
        MainWindow window(newDocument(), fakeTools(), real);
        QVERIFY(isReady(window));
        Answers answers;
        answers.press("OK");
        window.open(name.isEmpty() ? files.path("none.docx") : files.put(name, content), true);
        QTRY_COMPARE(answers.said.size(), 1);
        QVERIFY2(answers.said.constFirst().contains(expected), qPrintable(answers.said.constFirst()));
        QVERIFY(answers.areDone());
        QVERIFY(window.isVisible());
        QCOMPARE(MainWindow::all().size(), 1);
        QVERIFY(name.isEmpty() || files.contentOf(name) == content);
    }

    // The message belongs to code of the window that still runs.
    void aWindowStaysWhileAMessageWaits() {
        const FakeFiles files;
        MainWindow window(newDocument(), fakeTools(), {});
        QVERIFY(isReady(window));
        Answers answers;
        bool hasClosed = true;
        answers.then([&](QDialog& dialog) {
            hasClosed = window.close();
            QVERIFY(clickOn(dialog, "OK"));
        });
        window.open(files.path("none.docx"), true);
        QTRY_VERIFY(!hasClosed);
        QTRY_VERIFY(!QApplication::activeModalWidget());
        QVERIFY(window.isVisible());
        QVERIFY(answers.areDone());
        QVERIFY(window.close());
    }

    void aFileThatChangesWhileItOpensIsReadAgain() {
        Edited it;
        std::atomic<int> reads = 0;
        const auto change = [&] { // as long as before
            QFile file(it.path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QCOMPARE(file.write("TEST\nnew"), 8);
            QVERIFY(file.flush()); // else closing it sets the time
            QVERIFY(file.setFileTime(QDateTime::fromSecsSinceEpoch(1000 + ++reads, QTimeZone::UTC),
                                     QFileDevice::FileModificationTime));
        };
        it.files.fate->afterReading = [&] {
            if (reads < 2)
                change();
        };
        QVERIFY(it.open());
        QCOMPARE(textOf(*it.window), u"XYnew two three");
        Answers answers;
        use(*it.window, "save"); // without a question
        QVERIFY(waitForSave(*it.window));
        QCOMPARE(it.content(), QByteArray("TEST\nXYnew two three"));

        it.path = it.files.put("b.docx", before);
        reads = 0;
        it.files.fate->afterReading = change;
        answers.press("OK");
        it.window->open(it.path, true);
        QTRY_COMPARE(answers.said.size(), 1);
        QVERIFY(answers.areDone());
        QVERIFY(answers.said.constFirst().contains("another program keeps changing it"));
        QCOMPARE(reads.load(), 3);
    }

    void recentFilesAreInTheMenu() {
        const FakeFiles files;
        MainWindow window(text({u"mine"}), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        QVERIFY(!actionOf(window, "openRecent")->isEnabled());
        for (const char* name : {"a.docx", "R&D.docx"}) {
            window.open(files.put(name, before), true);
            QTRY_VERIFY(MainWindow::showing(files.path(name)));
        }
        const QMenu& menu = *actionOf(window, "openRecent")->menu();
        const QString folder = QFileInfo(files.directory.path()).fileName();
        QCOMPARE(menu.actions().size(), 2);
        QCOMPARE(menu.actions()[0]->text(), QString("&1 R&&D.docx (in %1)").arg(folder));
        QCOMPARE(menu.actions()[1]->text(), QString("&2 a.docx (in %1)").arg(folder));

        closeOthers(&window);
        menu.actions()[1]->trigger();
        QTRY_VERIFY(MainWindow::showing(files.path("a.docx")));
        // One that is gone leaves the menu.
        QVERIFY(QFile::remove(files.path("R&D.docx")));
        Answers answers;
        answers.press("OK");
        menu.actions()[1]->trigger();
        QTRY_COMPARE(answers.said.size(), 1);
        QTRY_COMPARE(recentFiles(), QStringList(files.path("a.docx")));
        QCOMPARE(menu.actions().size(), 1);
        QVERIFY(answers.areDone());
    }

    void droppedDocumentsOpen() {
        const FakeFiles files;
        MainWindow window(text({u"mine"}), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        drop(*window.canvas().viewport(), {files.put("a.docx", before)});
        QTRY_VERIFY(MainWindow::showing(files.path("a.docx")));
        drop(window, {files.put("b.docx", before)});
        QTRY_VERIFY(MainWindow::showing(files.path("b.docx")));
        drop(window, {files.put("c.txt", before), files.put("d.MD", before)});
        QTRY_VERIFY(MainWindow::showing(files.path("c.txt")));
        QTRY_VERIFY(MainWindow::showing(files.path("d.MD")));
        QCOMPARE(textOf(window), QString("mine"));
        QVERIFY(!isModified(window));
    }

#ifdef Q_OS_UNIX
    void aDroppedLinkToANetworkShareIsNotFollowed() {
        const FakeFiles files;
        MainWindow window(text({u"mine"}), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        QVERIFY(QFile::link("//server/share/a.docx", files.path("a.docx")));
        Answers answers;
        answers.press("OK");
        drop(window, {files.path("a.docx")});
        QTRY_COMPARE(answers.said.size(), 1);
        QVERIFY(answers.said.constFirst().contains("it is on a network share"));
        QVERIFY(answers.areDone());
    }
#endif

    void filesOfTheSystemOpen() {
        const QString path = QStringLiteral(DE_FIXTURE_DIR "/docx/garden.docx");
        const SystemFiles files;
        SystemFiles::open({});
        QCOMPARE(MainWindow::all().size(), 0);
        QFileOpenEvent event(path);
        QCoreApplication::sendEvent(qApp, &event); // with no window
        QTRY_VERIFY(MainWindow::showing(path));
        QTRY_COMPARE(MainWindow::all().size(), 1);
        const FakeFiles others; // read by the real reader
        Answers answers;
        answers.press("OK");
        SystemFiles::open({others.put("b.docx", "hello")});
        QTRY_COMPARE(answers.said.size(), 1);
        QVERIFY(answers.areDone());
    }

    void newMakesAnotherWindow() {
        MainWindow window(text({u"mine"}), fakeTools());
        QVERIFY(isReady(window));
        use(window, "new");
        QVERIFY(newest(window));
        QVERIFY(newest(window)->session().editor().document() == newDocument());
        QTRY_COMPARE(QApplication::activeWindow(), newest(window));
        window.activateWindow();
        QTRY_VERIFY(window.isActiveWindow());
        use(window, "close");
        QTRY_VERIFY(!window.isVisible());
        QCOMPARE(MainWindow::all().size(), 1);
    }

    // ---- Saving ----

    void theAppOffersNoSavingWithoutAWriter() {
        FileTools tools;
        tools.write = nullptr;
        MainWindow window(text({u"mine"}), fakeTools(), tools);
        QVERIFY(isReady(window));
        for (const ActionRegistry::Entry& entry : window.registry().entries())
            QVERIFY(!entry.id.startsWith("save"));
        type(window, "X");
        QVERIFY(window.isWindowModified());
        QCOMPARE(window.windowTitle(), QString("Untitled[*] – Editions (preview: cannot save)"));
        Answers none;
        QVERIFY(window.close());
        QVERIFY(none.areDone());
    }

    void saveWritesTheFile() {
        Edited it;
        QVERIFY(it.open());
        QCOMPARE(it.window->windowTitle(), QString("a.docx[*] – Editions"));
        QVERIFY(it.window->isWindowModified());
        use(*it.window, "save");
        QTRY_COMPARE(it.content(), QByteArray(after));
        QVERIFY(waitForSave(*it.window));
        QVERIFY(!it.window->isWindowModified());
        QCOMPARE(it.window->statusBar()->currentMessage(), QString("“a.docx” was saved."));
        // Back to what was saved, and away from it.
        use(*it.window, "undo");
        QVERIFY(it.window->isWindowModified());
        use(*it.window, "redo");
        QVERIFY(!it.window->isWindowModified());
        // Again, over what this window has written itself.
        type(*it.window, "Z");
        use(*it.window, "save");
        QTRY_COMPARE(it.content(), QByteArray("TEST\nXYZone two three"));
        QVERIFY(waitForSave(*it.window));
        QVERIFY(QDir(it.files.path("own")).isEmpty());
    }

    void pageNumbersAreSavedAsThePagesHaveThem() {
        const auto field = [](const std::string& code) {
            return "<w:fldSimple w:instr=\"" + code + "\"><w:r><w:t>9</w:t></w:r></w:fldSimple>";
        };
        const std::string contents =
            "<w:p><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r><w:r><w:instrText>TOC "
            "\\o</w:instrText></w:r>"
            "<w:r><w:fldChar w:fldCharType=\"separate\"/></w:r><w:hyperlink w:anchor=\"there\">" +
            field("PAGEREF there") + "</w:hyperlink><w:r><w:fldChar w:fldCharType=\"end\"/></w:r></w:p>";
        const std::string file =
            docx(contents + "<w:p>" + field("PAGEREF there") + field("NUMPAGES") + field("PAGE") +
                 "</w:p><w:p><w:r><w:br w:type=\"page\"/></w:r></w:p><w:p><w:bookmarkStart w:id=\"1\" "
                 "w:name=\"there\"/><w:r><w:t>x</w:t></w:r><w:bookmarkEnd w:id=\"1\"/></w:p>");
        for (const bool isFinished : {true, false}) {
            const FakeFiles files;
            FileTools tools;
            tools.ownFolder = files.path("own");
            tools.recoveryFolder = files.path("recovery");
            LayoutTools layout = fakeTools();
            if (!isFinished) // only what is laid out at once, with the numbers from the file
                layout.workerDelay = std::chrono::hours{1};
            MainWindow window(newDocument(), layout, tools);
            QVERIFY(isReady(window));
            window.open(files.put("a.docx", QByteArray::fromStdString(file)), true);
            QVERIFY(waitForAnother(window));
            MainWindow& opened = *newest(window);
            if (isFinished)
                QTRY_VERIFY(opened.session().layout().isSettled());
            const Document unsaved = opened.session().editor().document();
            use(opened, "save");
            QVERIFY(waitForSave(opened));
            QCOMPARE(opened.statusBar()->currentMessage(), QString("“a.docx” was saved."));
            QCOMPARE(opened.session().layout().isSettled(), isFinished);
            QVERIFY(opened.session().editor().document().stories == unsaved.stories);

            const Bytes saved = bytesOf(files.contentOf("a.docx"));
            MemorySource source(saved);
            const auto package = OpcPackage::read(source, {});
            QVERIFY2(package.ok(), package.ok() ? "" : package.error().message.c_str());
            const auto bytes = OpcPackage::bytesOf(*package.value().mainPart());
            QVERIFY(bytes.ok());
            QString numbers;
            const QString xml = QString::fromUtf8(reinterpret_cast<const char*>(bytes.value().data()),
                                                  static_cast<qsizetype>(bytes.value().size()));
            for (const QRegularExpressionMatch& each :
                 QRegularExpression(QStringLiteral("<w:t>(\\d)</w:t>")).globalMatch(xml))
                numbers += each.captured(1);
            QCOMPARE(numbers, QString(isFinished ? "2221" : "9999"));
            closeOthers(&window);
        }
    }

    void editsDuringASaveAreUnsaved() {
        Edited it;
        QVERIFY(it.open());
        it.files.fate->isHeld = true;
        use(*it.window, "save");
        QVERIFY(!isIdle(*it.window) && !actionOf(*it.window, "save")->isEnabled());
        type(*it.window, "Z");
        QTRY_VERIFY(isWorking(*it.window));
        it.files.fate->isHeld = false;
        QVERIFY(waitForSave(*it.window));
        QCOMPARE(it.content(), QByteArray(after));
        QVERIFY(isModified(*it.window));
        use(*it.window, "undo");
        QVERIFY(!isModified(*it.window));
    }

    void aStoppedSaveLeavesTheFile() {
        Edited it;
        QVERIFY(it.open());
        it.files.fate->isHeld = true;
        use(*it.window, "save");
        QTRY_VERIFY(isWorking(*it.window));
        Answers none;
        click(barOf(*it.window, "Work on files"), "Stop");
        QVERIFY(waitForSave(*it.window));
        QCOMPARE(it.content(), QByteArray(before));
        QVERIFY(isModified(*it.window));
        QCOMPARE(it.window->statusBar()->currentMessage(), QString("Stopped. “a.docx” is as it was."));
        QVERIFY(none.areDone());
    }

    void aNewDocumentAsksForItsPlaceAndACopyLeavesItThere() {
        const FakeFiles files;
        MainWindow window(text({u"mine"}), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        type(window, "X");
        Answers answers;
        answers.then([](QDialog& dialog) { dialog.reject(); });
        use(window, "save");
        QVERIFY(isModified(window));
        answers.choose(files.path("a")); // it gets its end
        use(window, "save");
        QVERIFY(waitForSave(window));
        QCOMPARE(files.contentOf("a.docx"), QByteArray("TEST\nXmine"));
        QCOMPARE(window.session().file().path, files.path("a.docx"));
        QCOMPARE(recentFiles(), QStringList(files.path("a.docx")));

        type(window, "Y");
        answers.choose(files.path("copy.docx"));
        use(window, "saveCopy");
        QVERIFY(waitForSave(window));
        QCOMPARE(files.contentOf("copy.docx"), QByteArray("TEST\nXYmine"));
        QCOMPARE(window.session().file().path, files.path("a.docx"));
        QVERIFY(isModified(window));

        answers.choose(files.path("b.docx"));
        use(window, "saveAs");
        QVERIFY(waitForSave(window));
        QVERIFY(window.windowTitle().startsWith("b.docx") && !isModified(window));
        QCOMPARE(files.contentOf("a.docx"), QByteArray("TEST\nXmine"));
        QVERIFY(answers.areDone());
    }

    void aNameWithADotStillGetsTheEnding() {
        const FakeFiles files;
        MainWindow window(text({u"mine"}), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        files.put("Chapter 1.2.docx", "theirs");
        Answers answers;
        answers.choose(files.path("Chapter 1.2")).press("Cancel"); // that one is there
        use(window, "saveAs");
        QVERIFY(waitForSave(window));
        QVERIFY(answers.areDone());
        QVERIFY(answers.said.constFirst().startsWith("“Chapter 1.2.docx” is there already."));
        QCOMPARE(files.contentOf("Chapter 1.2.docx"), QByteArray("theirs"));

        answers.choose(files.path("Chapter 1.2")).press("Replace");
        use(window, "saveAs");
        QVERIFY(waitForSave(window));
        answers.choose(files.path("Chapter 1.2"));
        use(window, "exportPdf");
        QVERIFY(waitForSave(window));
        answers.choose(files.path("B.DOCX"));
        use(window, "saveCopy");
        QVERIFY(waitForSave(window));
        QVERIFY(answers.areDone());
        QCOMPARE(files.contentOf("Chapter 1.2.docx"), QByteArray("TEST\nmine"));
        QCOMPARE(files.names(), (QStringList{"B.DOCX", "Chapter 1.2.docx", "Chapter 1.2.pdf"}));
    }

    void filesAreTheSameByTheirPlaceAlsoIfTheyAreGone() {
        const FakeFiles files;
        QVERIFY(QDir().mkpath(files.path("sub")));
        const QString there = files.put("a.docx", before);
        const QString gone = files.path("b.docx");
        QVERIFY(isSameFile(there, files.path("sub/../a.docx")));
        QVERIFY(isSameFile(gone, gone));
        QVERIFY(isSameFile(gone, files.path("sub/../b.docx")));
        QVERIFY(!isSameFile(gone, files.path("c.docx")));
        QVERIFY(!isSameFile(gone, files.path("sub/b.docx")));
        QVERIFY(!isSameFile(gone, there));
        QVERIFY(!isSameFile(files.path("none/a.docx"), files.path("no/a.docx")));
        QVERIFY(!isSameFile({}, gone));
    }

    void aCopyOfAFileThatIsGoneIsACopy() {
        Edited it;
        QVERIFY(it.open());
        QVERIFY(QFile::remove(it.path));
        Answers answers;
        answers.choose(it.files.path("copy.docx"));
        use(*it.window, "saveCopy");
        QVERIFY(waitForSave(*it.window));
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("copy.docx"), QByteArray(after));
        QCOMPARE(it.window->session().file().path, it.path);
        QVERIFY(isModified(*it.window));
    }

    void aFileThatIsOpenElsewhereIsNotReplaced() {
        Edited it;
        QVERIFY(it.open());
        MainWindow other(text({u"mine"}), fakeTools(), it.files.tools());
        QVERIFY(isReady(other));
        Answers answers;
        answers.choose(it.path).press("Yes").press("OK"); // Yes: to replace it, asked by the dialog for files
        use(other, "saveAs");
        QVERIFY(answers.areDone());
        QVERIFY(answers.said.last().contains("is open in Editions"));
        QCOMPARE(it.content(), QByteArray(before));
    }

    void twoWindowsCannotWriteToOnePlace_data() {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("name");
        for (const char* first : {"saveAs", "saveCopy", "exportPdf"})
            QTest::newRow(first) << first << (QLatin1String(first) == "exportPdf" ? "x.pdf" : "x.docx");
    }
    void twoWindowsCannotWriteToOnePlace() {
        QFETCH(QString, first);
        QFETCH(QString, name);
        const FakeFiles files;
        LayoutTools slow = fakeTools(); // the pages after the first ones wait
        slow.makeShaper = [make = slow.makeShaper, fate = files.fate] {
            while (fate->isHeld)
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            return make();
        };
        MainWindow one(manyPages(400), slow, files.tools());
        MainWindow two(text({u"second"}), fakeTools(), files.tools());
        QVERIFY(isReady(two));
        files.fate->isHeld = true;
        one.show();
        Answers answers;
        answers
            .then([&](QDialog& dialog) {
                dialog.findChild<QLineEdit*>()->setText(files.path(name));
                QTimer::singleShot(0, &two, [&] { // while the first one waits
                    use(two, first == "exportPdf" ? "exportPdf" : "saveAs");
                    files.fate->isHeld = false;
                });
                QMetaObject::invokeMethod(&dialog, "accept");
            })
            .choose(files.path(name))
            .press("OK");
        use(one, qPrintable(first));
        QVERIFY(QTest::qWaitFor([&] { return !files.fate->isHeld; }, patience));
        QVERIFY(waitForSave(one));
        QVERIFY(waitForSave(two));
        QVERIFY(answers.areDone());
        QCOMPARE(answers.said.size(), 1);
        QVERIFY(answers.said.constFirst().contains("is open in Editions"));
    }

    void aFileThatAnotherProgramHasChangedIsAskedAbout() {
        Edited it;
        QVERIFY(it.open());
        it.files.put("a.docx", "theirs");
        Answers answers;
        answers.press("Cancel");
        use(*it.window, "save");
        QVERIFY(waitForSave(*it.window));
        QCOMPARE(it.content(), QByteArray("theirs"));
        QVERIFY(isModified(*it.window));

        answers.press("Save a Copy…").choose(it.files.path("mine.docx"));
        use(*it.window, "save");
        QVERIFY(waitForSave(*it.window));
        QCOMPARE(it.content(), QByteArray("theirs"));
        QCOMPARE(it.files.contentOf("mine.docx"), QByteArray(after));

        answers.press("Replace");
        use(*it.window, "save");
        QVERIFY(waitForSave(*it.window));
        QCOMPARE(it.content(), QByteArray(after));
        QVERIFY(!isModified(*it.window));
        QVERIFY(answers.areDone());
    }

    void aLossIsAskedAboutBeforeTheFileIsReplaced() {
        Edited it;
        QVERIFY(it.open());
        it.files.fate->report = lost({u"a chart"});
        const auto save = [&] {
            use(*it.window, "save");
            QVERIFY(waitForSave(*it.window));
        };
        Answers answers;
        answers.then([&it](QDialog& dialog) {
            const auto& list = field<QListWidget>(dialog, "What the File Will Not Have");
            QCOMPARE(list.count(), 1);
            QVERIFY(list.item(0)->text().contains("a chart"));
            QCOMPARE(it.content(), QByteArray(before));
            QTest::keyClick(&dialog, Qt::Key_Escape);
        });
        save();
        QCOMPARE(it.content(), QByteArray(before));

        answers.press("Save a Copy…").choose(it.files.path("copy.docx"));
        save();
        QCOMPARE(it.content(), QByteArray(before));
        QCOMPARE(it.files.contentOf("copy.docx"), QByteArray(after));

        answers.press("Save"); // asks the next time as well
        save();
        QCOMPARE(it.content(), QByteArray(after));
        answers.then([](QDialog& dialog) {
            dialog.findChild<QCheckBox*>()->setChecked(true);
            click(dialog, "Save");
        });
        save();
        QVERIFY(answers.areDone());
        save(); // not again
        it.files.fate->report = lost({u"a chart", u"a video"});
        answers.press("Save"); // for a new kind
        save();
        QVERIFY(answers.areDone());
    }

    void theQuestionAboutLossesWorksByKeysInBothDirections_data() {
        QTest::addColumn<Qt::LayoutDirection>("direction");
        QTest::addRow("left to right") << Qt::LeftToRight;
        QTest::addRow("right to left") << Qt::RightToLeft;
    }
    void theQuestionAboutLossesWorksByKeysInBothDirections() {
        QFETCH(const Qt::LayoutDirection, direction);
        const auto restore = qScopeGuard([] { QGuiApplication::setLayoutDirection(Qt::LeftToRight); });
        QGuiApplication::setLayoutDirection(direction);
        Edited it;
        QVERIFY(it.open());
        it.files.fate->report = lost({u"a chart"});
        QStringList reached;
        Answers answers;
        answers.then([&](QDialog& dialog) {
            QWidget& list = field<QListWidget>(dialog, "What the File Will Not Have");
            list.setFocus();
            do {
                reached += QAccessible::queryAccessibleInterface(QApplication::focusWidget())
                               ->text(QAccessible::Name)
                               .remove(QChar('&'));
                QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            } while (!list.hasFocus() && reached.size() < 10);
            const auto* label = dialog.findChild<QLabel*>();
            QCOMPARE(label->layoutDirection(), direction);
            dialog.reject();
        });
        use(*it.window, "save");
        QVERIFY(waitForSave(*it.window));
        QVERIFY(answers.areDone());
        QCOMPARE(reached.size(), 5);
        QCOMPARE(reached.first(2),
                 QStringList({"What the File Will Not Have", "Do not ask again for this document"}));
        for (const char* button : {"Save", "Save a Copy…", "Cancel"})
            QVERIFY2(reached.contains(button), qPrintable(reached.join(", ")));
    }

    void aFileThatIsWrittenBadlyNeverReachesItsPlace() {
        Edited it;
        QVERIFY(it.open());
        for (std::optional<Error> FileFate::* what : {&FileFate::failure, &FileFate::badlyWritten}) {
            (*it.files.fate).*what = Error{ErrorCode::InvalidArgument, "a mistake in the writer", {}};
            Answers answers;
            answers.press("Close");
            use(*it.window, "save");
            QVERIFY(waitForSave(*it.window));
            QVERIFY(answers.areDone());
            QVERIFY(answers.said.constFirst().startsWith("“a.docx” was not saved: a mistake in the writer."));
            QCOMPARE(it.content(), QByteArray(before));
            QVERIFY(isModified(*it.window));
            (*it.files.fate).*what = std::nullopt;
        }
    }

    void aFolderThatIsGoneOffersAnotherPlace() {
        Edited it;
        QVERIFY(QDir().mkpath(it.files.path("gone")));
        it.path = it.files.put("gone/a.docx", before);
        QVERIFY(it.open());
        QVERIFY(QDir(it.files.path("gone")).removeRecursively());
        Answers answers;
        answers.press("Choose Another Place…").choose(it.files.path("b.docx"));
        use(*it.window, "save");
        QTRY_COMPARE(it.files.contentOf("b.docx"), QByteArray(after));
        QVERIFY(waitForSave(*it.window));
        QVERIFY(answers.areDone());
        QVERIFY(!isModified(*it.window));
    }

    void aPartOfAFileIsNotSavedOverItWithoutAWarning() {
        Edited it;
        it.files.fate->isPartial = true;
        QVERIFY(it.open());
        Answers answers;
        answers.press("Cancel");
        use(*it.window, "save");
        QVERIFY(isIdle(*it.window));
        QCOMPARE(it.content(), QByteArray(before));
        for (int i = 0; i < 2; ++i) { // the second time without a question
            if (i == 0)
                answers.press("Save");
            use(*it.window, "save");
            QVERIFY(waitForSave(*it.window));
            QCOMPARE(it.content(), QByteArray(after));
        }
        QVERIFY(answers.areDone());
    }

    void aCopyOverTheOwnFileIsASave() {
        Edited it;
        it.files.fate->isPartial = true;
        QVERIFY(it.open());
        it.files.fate->report = lost({u"shape"});
        it.files.put("a.docx", "theirs, longer");
        Answers answers;
        answers.choose(it.files.path("b.docx")).press("Save a Copy…"); // what the file will not have
        answers.choose(it.path).press("Yes");                          // over the own file
        answers.press("Save").press("Save").press("Cancel");           // a part is missing, losses, changed
        use(*it.window, "saveAs");
        QVERIFY(waitForSave(*it.window));
        QVERIFY(answers.areDone());
        QVERIFY(answers.said.constLast().startsWith("Another program has changed “a.docx”"));
        QCOMPARE(it.content(), QByteArray("theirs, longer"));
        QCOMPARE(it.files.names(), QStringList("a.docx"));
        QVERIFY(isModified(*it.window));
    }

    void closingAsksAboutChanges() {
        Edited it;
        QVERIFY(it.open());
        Answers answers;
        answers.press("Cancel");
        QVERIFY(!it.window->close()); // it asks later
        QTRY_VERIFY(answers.areEmpty());
        QTRY_VERIFY(isIdle(*it.window));
        QVERIFY(it.window->isVisible());
        QVERIFY(answers.said.constFirst().startsWith("Do you want to save the changes in “a.docx”?"));

        it.files.fate->badlyWritten = Error{ErrorCode::InvalidArgument, "a mistake", {}};
        answers.press("Save").press("Close"); // it stays if that fails
        QVERIFY(!it.window->close());
        QTRY_VERIFY(answers.areEmpty());
        QTRY_VERIFY(isIdle(*it.window));
        QVERIFY(it.window->isVisible());
        QCOMPARE(it.content(), QByteArray(before));

        it.files.fate->badlyWritten.reset();
        answers.press("Save");
        QVERIFY(closes(*it.window));
        QCOMPARE(it.content(), QByteArray(after));
        QVERIFY(answers.areDone());
    }

    void changesCanBeGivenUp() {
        Edited it;
        QVERIFY(it.open());
        Answers answers;
        answers.press(QMessageBox(QMessageBox::NoIcon, "", "", QMessageBox::Discard)
                          .button(QMessageBox::Discard)
                          ->text()
                          .remove(QChar('&')));
        QVERIFY(closes(*it.window));
        QCOMPARE(it.content(), QByteArray(before));
        QVERIFY(answers.areDone());
    }

    void closingWaitsForASave() {
        Edited it;
        QVERIFY(it.open());
        it.files.fate->isHeld = true;
        use(*it.window, "save");
        QTimer::singleShot(50, this, [&] { it.files.fate->isHeld = false; });
        Answers none;
        QVERIFY(closes(*it.window));
        QCOMPARE(it.content(), QByteArray(after));
        QVERIFY(none.areDone());
    }

    void closingWaitsForWhatGoesToAnotherPlace_data() {
        QTest::addColumn<bool>("isPdf");
        QTest::newRow("export") << true;
        QTest::newRow("save") << false;
    }
    void closingWaitsForWhatGoesToAnotherPlace() {
        QFETCH(const bool, isPdf);
        Edited it;
        QVERIFY(it.open());
        it.files.fate->isHeld = true;
        QVERIFY(QDir().mkpath(it.files.path("gone")));
        const QString name = isPdf ? "x.pdf" : "b.docx";
        Answers answers;
        answers.choose(it.files.path("gone/" + name))
            .press("Choose Another Place…")
            .choose(it.files.path(name));
        // The folder goes as soon as the work begins.
        const auto removing = connect(actionOf(*it.window, "exportPdf"), &QAction::enabledChanged, this,
                                      [&] { QDir(it.files.path("gone")).removeRecursively(); });
        if (isPdf)
            it.window->session().editor().undo();
        use(*it.window, isPdf ? "exportPdf" : "saveAs");
        disconnect(removing);
        it.files.fate->isHeld = false;
        QVERIFY(closes(*it.window));
        QVERIFY(answers.areDone());
        QVERIFY(it.files.contentOf(name).startsWith(isPdf ? "%PDF" : after));
    }

    void quitDuringTheQuestionOfAWindowWaitsForTheAnswer() {
        Edited it;
        QVERIFY(it.open());
        Answers answers;
        const auto quitTwice = [&](const char* button) {
            answers.then([button](QDialog& question) {
                QVERIFY(!sendQuit());
                QVERIFY(!sendQuit());
                QVERIFY(question.isVisible());
                clickOn(question, button);
            });
        };
        quitTwice("Cancel");
        QVERIFY(!quitsAfter([&] { it.window->close(); }, [&] { return answers.areEmpty(); }));
        QVERIFY(it.window->isVisible());
        QVERIFY(isModified(*it.window));

        quitTwice("Save");
        QVERIFY(quitsAfter([&] { it.window->close(); }));
        QCOMPARE(it.content(), QByteArray(after));
        QVERIFY(answers.areDone());
    }

    void quitDuringASaveWaitsForIt() {
        Edited it;
        QVERIFY(it.open());
        it.files.fate->isHeld = true;
        Answers none;
        QVERIFY(quitsAfter([&] {
            use(*it.window, "save");
            QVERIFY(!sendQuit());
            QTimer::singleShot(20, &it.start, [&] { // it waits now
                QVERIFY(!sendQuit());
                it.files.fate->isHeld = false;
            });
        }));
        QCOMPARE(it.content(), QByteArray(after));
        QVERIFY(none.areDone());
    }

    void quitEndsOnlyWhenAllWindowsHaveAgreed() {
        Edited it;
        QVERIFY(it.open());
        MainWindow other(text({u"one two three"}), fakeTools(), it.files.tools());
        QVERIFY(isReady(other));
        other.session().file().path = it.files.put("b.docx", before);
        type(other, "XY");
        Answers answers;
        answers.press("Save").press("Cancel");
        QVERIFY(!quitsAfter([] { QVERIFY(!sendQuit()); }, [&] { return answers.areEmpty(); }));
        QCOMPARE(MainWindow::all().size(), 1); // the other one is saved, whichever it was
        QVERIFY(isModified(*MainWindow::all().constFirst()));
        QVERIFY((it.content() == after) != (it.files.contentOf("b.docx") == after));

        answers.press("Save");
        QVERIFY(quitsAfter([] { QVERIFY(!sendQuit()); }));
        QCOMPARE(it.content(), QByteArray(after));
        QCOMPARE(it.files.contentOf("b.docx"), QByteArray(after));
        QVERIFY(answers.areDone());
    }

    // ---- PDF and paper ----

    void theExportWritesAPdfOnlyWhole() {
        const FakeFiles files;
        MainWindow window(manyPages(30), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        files.put("a.pdf", "old");
        Answers answers;
        answers.choose(files.path("a.pdf")).press("Yes");
        use(window, "exportPdf");
        QVERIFY(waitForSave(window));
        const QByteArray written = files.contentOf("a.pdf");
        const PdfFile pdf(std::as_bytes(std::span(written)));
        QVERIFY(pdf.isWhole());
        QCOMPARE(pdf.pageCount(), std::size_t{30});
        QCOMPARE(window.statusBar()->currentMessage(), QString("“a.pdf” was written."));
        QVERIFY(!isModified(window));
        QCOMPARE(window.session().file().path, QString());

        // One that fails leaves what is there.
        files.put("a.pdf", "old");
        QVERIFY(QDir(files.path("own")).removeRecursively());
        files.put("own", "a file has its name");
        window.activateWindow();
        answers.choose(files.path("a.pdf")).press("Yes").press("Close");
        use(window, "exportPdf");
        QVERIFY(waitForSave(window));
        QVERIFY(answers.areDone());
        QCOMPARE(files.contentOf("a.pdf"), QByteArray("old"));
    }

    void anExportAfterALayoutThatFailedTriesOnceMore() {
        const FakeFiles files;
        std::atomic<bool> isBroken = true;
        LayoutTools tools = fakeTools();
        const std::thread::id here = std::this_thread::get_id();
        tools.makeShaper = [make = tools.makeShaper, here, &isBroken] {
            if (isBroken && std::this_thread::get_id() != here)
                throw std::bad_alloc();
            return make();
        };
        MainWindow window(manyPages(400), tools, files.tools());
        const QSignalSpy failures(&window.session().layout(), &LayoutController::layoutFailed);
        window.show();
        QTRY_COMPARE(failures.size(), 1);
        Answers answers;
        // Should it wait without an end.
        QTimer::singleShot(patience / 2, &window, [&] {
            for (auto* each : window.findChildren<QProgressDialog*>())
                Q_EMIT each->canceled();
        });
        answers.choose(files.path("x.pdf")).press("OK");
        use(window, "exportPdf");
        QVERIFY(waitForSave(window));
        QVERIFY(answers.areDone());
        QVERIFY(answers.said.constLast().startsWith("Not all pages can be laid out"));
        QCOMPARE(failures.size(), 2);
        QVERIFY(files.names().isEmpty());

        isBroken = false;
        answers.choose(files.path("x.pdf"));
        use(window, "exportPdf");
        QVERIFY(waitForSave(window));
        QVERIFY(answers.areDone());
        QCOMPARE(files.names(), QStringList("x.pdf"));
    }

    void theExportSaysWhatThePdfDoesNotHave() {
        const FakeFiles files;
        Image damaged = imageOf(quarters(40, 20));
        damaged.blob = Blob(std::vector<std::byte>(100));
        Paragraph paragraph = p({r(u"a "), obj(damaged)});
        paragraph.id = {1};
        MainWindow window(withBody(pages(p()), blocks(std::move(paragraph))), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        Answers answers;
        answers.choose(files.path("a.pdf"));
        use(window, "exportPdf");
        QVERIFY(waitForSave(window));
        QCOMPARE(noticeOf(window),
                 QString("“a.pdf” was written. It does not have everything: 1 thing missing."));
        QStringList lines;
        answers.then([&lines](QDialog& dialog) {
            lines += field<QListWidget>(dialog, "Missing in the File").item(0)->text();
            click(dialog, "Close");
        });
        click(barOf(window, "About this file"), "Details…");
        QCOMPARE(lines, QStringList("Missing: A picture that cannot be read"));
        QVERIFY(answers.areDone());
    }

    void printingTakesThePagesThatWereChosen() {
        const FakeFiles files;
        FileTools tools = files.tools();
        tools.askForPrinter = [&](QPrinter& printer, int count, QWidget*) {
            if (count != 30)
                return false;
            printer.setOutputFormat(QPrinter::PdfFormat);
            printer.setOutputFileName(files.path("out.pdf"));
            // Again, as the printer that was set before may not have had paper of this size.
            printer.setPageLayout(QPageLayout(QPageSize(QSizeF(80, 120), QPageSize::Point),
                                              QPageLayout::Landscape, QMarginsF()));
            printer.setPageRanges(QPageRanges::fromString("2-4,7"));
            return true;
        };
        MainWindow window(manyPages(30), fakeTools(), tools);
        QVERIFY(isReady(window));
        use(window, "print");
        const QByteArray written = files.contentOf("out.pdf");
        const PdfFile pdf(std::as_bytes(std::span(written)));
        QVERIFY(pdf.isWhole());
        QCOMPARE(pdf.pageCount(), std::size_t{4});
        QVERIFY(std::abs(pdf.sizeOf(0).width() - 120) < 1 && std::abs(pdf.sizeOf(0).height() - 80) < 1);
    }

    void printingNoneOfThePagesSaysSo() {
        FakeFiles files;
        FileTools tools = files.tools();
        tools.askForPrinter = [&](QPrinter& printer, int, QWidget*) {
            printer.setOutputFormat(QPrinter::PdfFormat);
            printer.setOutputFileName(files.path("printed.pdf"));
            printer.setPageRanges(QPageRanges::fromString("7-9"));
            return true;
        };
        MainWindow window(text({u"mine"}), fakeTools(), tools);
        QVERIFY(isReady(window));
        Answers answers;
        answers.press("OK");
        use(window, "print");
        QVERIFY(answers.areDone());
        QVERIFY(
            answers.said.constFirst().startsWith("Nothing was printed. The last page of the document is 1."));
        QVERIFY(files.names().isEmpty());
    }

    void printingCanBeStoppedAndUsesThePaperThatWasChosen() {
        const FakeFiles files;
        MainWindow window(manyPages(5), fakeTools(), files.tools());
        QVERIFY(isReady(window));
        const LayoutState& layout = window.session().layout().state();
        const auto print = [&](const QString& name, const std::optional<QPageSize>& paper, int most) {
            QPrinter printer;
            prepare(printer, layout, "title");
            printer.setOutputFormat(QPrinter::PdfFormat);
            printer.setOutputFileName(files.path(name));
            if (paper)
                printer.setPageSize(*paper);
            return printPages(printer, layout, [&](int done, int all) { return all == 5 && done < most; });
        };
        QCOMPARE(print("some.pdf", {}, 2), Printing::Stopped);
        QCOMPARE(print("all.pdf", QPageSize(QPageSize::A5), 5), Printing::Done);
        const QByteArray written = files.contentOf("all.pdf");
        const PdfFile pdf(std::as_bytes(std::span(written)));
        QCOMPARE(pdf.pageCount(), std::size_t{5});
        // The pages are wide, so the paper lies.
        QVERIFY(std::abs(pdf.sizeOf(4).width() - 595) < 2 && std::abs(pdf.sizeOf(4).height() - 420) < 2);
    }
};

QTEST_MAIN(FilesTest)
#include "files_test.moc"
