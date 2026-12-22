#include "app/main_window.h"

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QMenuBar>
#include <QRegularExpression>
#include <QTest>
#include <QTimer>

namespace {

QtMessageHandler qtestHandler = nullptr;

// The offscreen platform prints this whenever a window has a minimum size. Everything else passes through.
void dropSizeHintNotice(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (message != QLatin1String("This plugin does not support propagateSizeHints()"))
        qtestHandler(type, context, message);
}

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

QMenu* fileMenu(const de::MainWindow& window) {
    const auto menus = window.menuBar()->actions();
    return menus.size() == 1 ? menus.front()->menu() : nullptr;
}

QAction* quitAction(const de::MainWindow& window) {
    const QMenu* menu = fileMenu(window);
    return menu && menu->actions().size() == 1 ? menu->actions().front() : nullptr;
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

class MainWindowTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        qtestHandler = qInstallMessageHandler(dropSizeHintNotice);
#ifdef Q_OS_MACOS
        // The offscreen theme asks for "Sans Serif", which macOS lacks, and Qt warns about the lookup.
        QApplication::setFont(QFont(QStringLiteral("Helvetica")));
#endif
    }

    // Qt reports broken connections and shortcuts only as warnings, which otherwise pass unnoticed.
    void init() { QTest::failOnWarning(QRegularExpression(QStringLiteral(".*"))); }

    void cleanupTestCase() { qInstallMessageHandler(qtestHandler); }

    void showsAWindowCalledEditions() {
        de::MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.isVisible());
        QCOMPARE(window.windowTitle(), QString("Editions"));
    }

    void menuBarHoldsOnlyFileWithOnlyQuit() {
        const de::MainWindow window;
        const QMenu* menu = fileMenu(window);
        QVERIFY(menu);
        QCOMPARE(menu->title(), QString("&File"));
        const QAction* quit = quitAction(window);
        QVERIFY(quit);
        QCOMPARE(quit->text(), QString("&Quit"));
        QCOMPARE(quit->menuRole(), QAction::QuitRole);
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
