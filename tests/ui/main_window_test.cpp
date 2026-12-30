#include "app/action_registry.h"
#include "app/file_tools.h"
#include "app/main_window.h"
#include "app/page_canvas.h"
#include "core/style/default_document.h"
#include "ui/fake_files.h"
#include "ui/window_test.h"

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QKeySequence>
#include <QLabel>
#include <QMap>
#include <QMenu>
#include <QMenuBar>
#include <QScopeGuard>
#include <QScrollBar>
#include <QStatusBar>
#include <QTest>
#include <QTimer>
#ifdef DE_HAS_GUI_PRIVATE
#include <private/qguiapplication_p.h>
#include <qpa/qplatformtheme.h>
#endif

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace {

// Stands in for a close prompt: counts close requests and can refuse them.
class CloseWatcher : public QObject {
public:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::Close)
            return QObject::eventFilter(watched, event);
        ++requests;
        if (refuse)
            event->ignore();
        return refuse;
    }
    int requests = 0;
    bool refuse = false;
};

QAction* action(const de::MainWindow& window, const char* id) {
    for (const de::ActionRegistry::Entry& entry : window.registry().entries())
        if (entry.id == QLatin1String(id))
            return entry.action;
    return nullptr;
}
QAction* quitAction(const de::MainWindow& window) { return action(window, "quit"); }

#ifdef DE_HAS_GUI_PRIVATE
// A desktop with other standard keys.
class Desktop : public QPlatformTheme {
public:
    explicit Desktop(KeyboardSchemes scheme) : scheme_(scheme) {}
    QVariant themeHint(ThemeHint hint) const override {
        return hint == KeyboardScheme ? QVariant(static_cast<int>(scheme_)) : QPlatformTheme::themeHint(hint);
    }

private:
    KeyboardSchemes scheme_;
};
#endif

QStringList statusOf(const de::MainWindow& window) {
    QStringList result;
    for (const QLabel* label : window.statusBar()->findChildren<QLabel*>())
        if (label->isVisible())
            result += label->text();
    return result;
}

// Runs the application like main() does, performs the action, and reports whether the application ended by
// itself.
template <class Action> bool quitsAfter(Action action) {
    constexpr int stillRunning = 1;
    QTimer::singleShot(0, qApp, action);
    QTimer guard;
    guard.setSingleShot(true);
    QObject::connect(&guard, &QTimer::timeout, qApp, [] { QCoreApplication::exit(stillRunning); });
    guard.start(500);
    return QApplication::exec() != stillRunning;
}

} // namespace

class MainWindowTest : public de::test::WindowTest {
    Q_OBJECT

private slots:
    void showsAWindowCalledEditions() {
        de::MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.isVisible());
        QCOMPARE(window.windowTitle(), QString("Untitled[*] – Editions"));
    }

    void savingWritesAndChecksADocxFile() {
        const de::FileTools tools;
        QVERIFY(tools.canSave());
        const de::Document document = de::defaultDocument(de::PageSize::A4);
        de::MemorySink sink;
        const auto report = tools.write(document, {}, sink, {});
        QVERIFY(report.ok());
        QVERIFY(report.value().items.empty());
        de::MemorySource source(sink.bytes());
        QVERIFY(tools.verify(document, {}, source, {}).ok());
        QVERIFY(tools.import(de::FileFormat::Docx, source, tools.limits, {}, {}).ok());
    }

    void menusShowTheTableOfActions() {
        const de::MainWindow window;
        QStringList titles;
        QList<QAction*> shown;
        for (const QAction* menu : window.menuBar()->actions()) {
            titles += menu->text();
            for (QAction* each : menu->menu()->actions())
                if (!each->isSeparator())
                    shown += each;
        }
        QCOMPARE(titles, QStringList({"&File", "&Edit", "&View", "&Insert", "F&ormat", "&Table", "&Page"}));
        QList<QAction*> expected;
        for (const de::ActionRegistry::Entry& entry : window.registry().entries())
            expected += entry.action;
        QCOMPARE(shown, expected);
    }

    void everyActionHasATextAShortcutAndAnAccessibleName() {
        const de::MainWindow window(de::newDocument(), {}, de::test::FakeFiles().tools());
        QStringList known;
        QVERIFY(!window.registry().entries().empty());
        for (const de::ActionRegistry::Entry& entry : window.registry().entries()) {
            QVERIFY(!entry.id.isEmpty());
            QVERIFY2(!known.contains(entry.id), qPrintable(entry.id));
            known += entry.id;
            QVERIFY2(!entry.action->text().isEmpty(), qPrintable(entry.id));
            QVERIFY2(!entry.action->shortcuts().isEmpty(), qPrintable(entry.id));
            for (const QKeySequence& keys : entry.action->shortcuts()) {
                QVERIFY2(!known.contains(keys.toString()), qPrintable(entry.id)); // each only once
                known += keys.toString();
            }
        }
        for (const QAction* each : window.menuBar()->actions()) {
            QAccessibleInterface* menu = QAccessible::queryAccessibleInterface(each->menu());
            for (int i = 0; i < menu->childCount(); ++i)
                if (menu->child(i)->role() != QAccessible::Separator)
                    QVERIFY(!menu->child(i)->text(QAccessible::Name).isEmpty());
        }
    }

    // Qt gives other standard keys on other desktops, so all of them are tried on each system.
    void noTwoActionsShareAKeyOnAnyDesktop() {
#ifdef DE_HAS_GUI_PRIVATE
        for (const QPlatformTheme::KeyboardSchemes scheme :
             {QPlatformTheme::WindowsKeyboardScheme, QPlatformTheme::MacKeyboardScheme,
              QPlatformTheme::X11KeyboardScheme, QPlatformTheme::KdeKeyboardScheme,
              QPlatformTheme::GnomeKeyboardScheme, QPlatformTheme::CdeKeyboardScheme}) {
            Desktop desktop(scheme);
            const auto restore =
                qScopeGuard([before = std::exchange(QGuiApplicationPrivate::platform_theme, &desktop)] {
                    QGuiApplicationPrivate::platform_theme = before;
                });
            const de::MainWindow window(de::newDocument(), {},
                                        de::test::FakeFiles().tools()); // with those for saving
            QMap<QString, QString> known;
            for (const de::ActionRegistry::Entry& entry : window.registry().entries())
                for (const QKeySequence& keys : entry.action->shortcuts()) {
                    const QString other = known.value(keys.toString());
                    QVERIFY2(other.isEmpty(), qPrintable(QString("%1: %2 and %3, scheme %4")
                                                             .arg(keys.toString(), other, entry.id)
                                                             .arg(static_cast<int>(scheme))));
                    known.insert(keys.toString(), entry.id);
                }
            // Nor one that the text needs. Of those with several keys, one is enough.
            for (const QKeySequence::StandardKey key :
                 {QKeySequence::MoveToNextWord, QKeySequence::MoveToPreviousWord,
                  QKeySequence::SelectNextWord, QKeySequence::SelectPreviousWord,
                  QKeySequence::MoveToStartOfLine, QKeySequence::MoveToEndOfLine,
                  QKeySequence::MoveToStartOfDocument, QKeySequence::MoveToEndOfDocument,
                  QKeySequence::DeleteStartOfWord, QKeySequence::DeleteEndOfWord,
                  QKeySequence::InsertParagraphSeparator, QKeySequence::InsertLineSeparator})
                if (const QList<QKeySequence> keys = QKeySequence::keyBindings(key); !keys.isEmpty())
                    QVERIFY2(!known.contains(keys.front().toString()),
                             qPrintable(keys.front().toString() + known.value(keys.front().toString())));
        }
#endif
    }

    void noTwoEntriesOfAMenuShareAMnemonic() {
        de::MainWindow window(de::newDocument(), {}, de::test::FakeFiles().tools());
        QList<QMenu*> menus = window.canvas().findChildren<QMenu*>();
        for (const QAction* each : window.menuBar()->actions())
            menus += each->menu();
        for (const QMenu* menu : std::as_const(menus)) {
            QMap<QString, QString> known;
            for (const QAction* each : menu->actions()) {
                // QKeySequence::mnemonic() gives none on macOS.
                const qsizetype sign = each->text().indexOf(QChar('&'));
                if (sign < 0)
                    continue;
                const QString key = each->text().mid(sign + 1, 1).toUpper();
                QVERIFY2(!known.contains(key), qPrintable(known.value(key) + " and " + each->text()));
                known.insert(key, each->text());
            }
        }
    }

    void quitHasItsRole() {
        const de::MainWindow window;
        QVERIFY(quitAction(window));
        QCOMPARE(quitAction(window)->menuRole(), QAction::QuitRole);
    }

    void theCanvasHasANameAndTheFocus() {
        de::MainWindow window;
        QVERIFY(de::test::isReady(window));
        QVERIFY(window.canvas().hasFocus());
        QCOMPARE(window.canvas().accessibleName(), QString("Document"));
    }

    void theStatusBarShowsPageAndZoom() {
        de::MainWindow window(de::test::manyPages(30), de::test::fakeTools());
        QVERIFY(de::test::isReady(window));
        QCOMPARE(statusOf(window), QStringList({"Page 1 of 30", "100%"}));
        window.canvas().verticalScrollBar()->setValue(window.canvas().verticalScrollBar()->maximum());
        window.canvas().setZoom(1.504);
        window.canvas().verticalScrollBar()->setValue(window.canvas().verticalScrollBar()->maximum());
        QCOMPARE(statusOf(window), QStringList({"Page 27 of 30", "150%"}));
    }

    void zoomHasSteps() {
        de::MainWindow window;
        QVERIFY(de::test::isReady(window));
        const de::PageCanvas& canvas = window.canvas();
        QVERIFY(action(window, "zoomIn") && action(window, "zoomOut") && action(window, "actualSize"));
        QVERIFY(!action(window, "actualSize")->isEnabled());
        for (const double zoom : {1.25, 1.5, 2.0, 3.0, 4.0}) {
            QVERIFY(action(window, "zoomIn")->isEnabled());
            action(window, "zoomIn")->trigger();
            QCOMPARE(canvas.zoom(), zoom);
        }
        QVERIFY(!action(window, "zoomIn")->isEnabled());
        action(window, "actualSize")->trigger();
        QCOMPARE(canvas.zoom(), 1.0);
        for (const double zoom : {0.75, 0.5, 0.25}) {
            QVERIFY(action(window, "zoomOut")->isEnabled());
            action(window, "zoomOut")->trigger();
            QCOMPARE(canvas.zoom(), zoom);
        }
        QVERIFY(!action(window, "zoomOut")->isEnabled());
        // By its key.
        const QKeyCombination key = action(window, "zoomIn")->shortcuts().front()[0];
        QTest::keyClick(&window.canvas(), key.key(), key.keyboardModifiers());
        QCOMPARE(canvas.zoom(), 0.5);
    }

    void noActionIsForALaterMilestone() {
        const de::MainWindow window;
        QStringList ids;
        for (const de::ActionRegistry::Entry& entry : window.registry().entries())
            ids += entry.id;
        QCOMPARE(ids, QStringList({"new",
                                   "open",
                                   "openRecent",
                                   "close",
                                   "save",
                                   "saveAs",
                                   "saveCopy",
                                   "exportPdf",
                                   "print",
                                   "quit",
                                   "undo",
                                   "redo",
                                   "cut",
                                   "copy",
                                   "paste",
                                   "pastePlain",
                                   "selectAll",
                                   "find",
                                   "findNext",
                                   "findPrevious",
                                   "replace",
                                   "zoomIn",
                                   "zoomOut",
                                   "actualSize",
                                   "goToToolbar",
                                   "insertImage",
                                   "insertTable",
                                   "insertFootnote",
                                   "deleteFootnote",
                                   "font",
                                   "paragraph",
                                   "styles",
                                   "bold",
                                   "italic",
                                   "underline",
                                   "textColor",
                                   "highlight",
                                   "copyFormat",
                                   "pasteFormat",
                                   "clearFormat",
                                   "alignLeft",
                                   "alignCenter",
                                   "alignRight",
                                   "justify",
                                   "lineSpacing",
                                   "bulletList",
                                   "numberedList",
                                   "multilevelList",
                                   "indentMore",
                                   "indentLess",
                                   "image",
                                   "wrapText",
                                   "order",
                                   "insertRowsAbove",
                                   "insertRowsBelow",
                                   "insertColumnsLeft",
                                   "insertColumnsRight",
                                   "deleteRows",
                                   "deleteColumns",
                                   "selectRows",
                                   "selectColumns",
                                   "selectTable",
                                   "tableProperties",
                                   "mergeCells",
                                   "splitCell",
                                   "pageSetup",
                                   "columns",
                                   "pageBreak",
                                   "columnBreak",
                                   "sectionBreak",
                                   "sectionBreakContinuous",
                                   "sectionBreakEven",
                                   "sectionBreakOdd",
                                   "editHeader",
                                   "editFooter",
                                   "differentFirstPage",
                                   "differentEvenPages",
                                   "sameAsBefore",
                                   "pageNumber",
                                   "pageCount",
                                   "leaveHeader"}));
    }

    void aLayoutThatFailsIsReported() {
        de::LayoutTools tools = de::test::fakeTools();
        std::chrono::steady_clock::time_point now;
        tools.clock = [&now] { return now += std::chrono::milliseconds{3}; }; // leaves work for the worker
        tools.makeShaper = [main = std::this_thread::get_id()]() -> std::unique_ptr<de::TextShaper> {
            if (std::this_thread::get_id() == main)
                return std::make_unique<de::test::FakeShaper>();
            return std::make_unique<de::test::BrokenShaper>();
        };
        de::Document document = de::test::manyPages(30);
        std::vector<de::Block> blocks;
        for (std::size_t i = 0; i < 150; ++i) { // no two alike, so that none is remembered
            de::Paragraph each = de::test::p(QString::number(i).toStdU16String());
            each.id = {i + 1};
            blocks.push_back(de::test::block(std::move(each)));
        }
        de::MainWindow window(de::test::withBody(document, de::BlockList(blocks)), tools);
        window.show();
        QTRY_COMPARE(window.statusBar()->currentMessage(),
                     QString("Not all pages can be shown. The text is safe."));
        QCOMPARE(window.session().editor().document().stories->body()->blocks.size(), std::size_t{150});
    }

    void menusHaveAccessibleNames() {
        const de::MainWindow window;
        QAccessibleInterface* bar = QAccessible::queryAccessibleInterface(window.menuBar());
        QVERIFY(bar && bar->child(0));
        QCOMPARE(bar->child(0)->text(QAccessible::Name), QString("File"));
    }

    void quitHasThePlatformShortcut() {
        const de::MainWindow window;
        const QAction* quit = quitAction(window);
        QVERIFY(quit);
        auto expected = QKeySequence::keyBindings(QKeySequence::Quit);
        if (expected.isEmpty()) // Windows has no standard Quit key
            expected = {QKeySequence(Qt::CTRL | Qt::Key_Q)};
        QCOMPARE(quit->shortcuts(), expected);
    }

    void quitClosesTheWindow() {
        de::MainWindow window;
        CloseWatcher watcher;
        window.installEventFilter(&watcher);
        window.show();
        QVERIFY(quitAction(window));
        QVERIFY(quitsAfter([&] { quitAction(window)->trigger(); }));
        QCOMPARE(watcher.requests, 1);
        QVERIFY(!window.isVisible());
    }

    void quitClosesEveryWindow() {
        de::MainWindow first;
        de::MainWindow second;
        first.show();
        second.show();
        QVERIFY(quitAction(first));
        QVERIFY(quitsAfter([&] { quitAction(first)->trigger(); }));
        QVERIFY(!first.isVisible());
        QVERIFY(!second.isVisible());
    }

    void quitCanBeRefusedByTheCloseEvent() {
        de::MainWindow window;
        CloseWatcher watcher;
        watcher.refuse = true;
        window.installEventFilter(&watcher);
        window.show();
        QVERIFY(quitAction(window));
        QVERIFY(!quitsAfter([&] { quitAction(window)->trigger(); }));
        QCOMPARE(watcher.requests, 1);
        QVERIFY(window.isVisible());
    }

    void quitShortcutClosesTheWindow() {
        de::MainWindow window;
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const QAction* quit = quitAction(window);
        QVERIFY(quit && !quit->shortcuts().isEmpty());
        const QKeyCombination key = quit->shortcuts().front()[0];
        QVERIFY(quitsAfter([&] { QTest::keyClick(&window, key.key(), key.keyboardModifiers()); }));
        QVERIFY(!window.isVisible());
    }
};

QTEST_MAIN(MainWindowTest)
#include "main_window_test.moc"
