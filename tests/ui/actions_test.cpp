#include "app/action_registry.h"
#include "app/main_window.h"
#include "ui/action_cases.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QDialog>
#include <QMenu>
#include <QMenuBar>
#include <QMetaObject>
#include <QStatusBar>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <cstddef>
#include <functional>

// Goes through the table of the actions in every place where the caret can be: there each action has an
// effect that can be seen, or is disabled. An action without a case below fails.

using namespace de;
using namespace de::test;

namespace {

void pressKey(QKeyCombination keys) {
    // Keys of their own, such as Copy, have no character, and QTest::keyClick() would warn about that.
    if (keys.key() >= Qt::Key_Back)
        QTest::sendKeyEvent(QTest::Click, QApplication::focusWidget(), keys.key(), QString(),
                            keys.keyboardModifiers());
    else
        QTest::keyClick(QApplication::focusWidget(), keys.key(), keys.keyboardModifiers());
}

// Presses the key. If that opens a dialog or menu, which has an event loop of its own, `act` gets it. Returns
// whether what opened is what was expected.
bool pressAnd(MainWindow& window, const QKeySequence& keys, Opens opens,
              const std::function<void(QWidget&)>& act) {
    bool wasDialog = false;
    QTimer watch; // not a single shot, as nobody knows when the dialog is there
    QObject::connect(&watch, &QTimer::timeout, &window, [&] {
        QWidget* dialog = QApplication::activeModalWidget();
        if (!dialog)
            return;
        watch.stop();
        wasDialog = true;
        dialog->activateWindow();
        if (opens == Opens::Dialog && QTest::qWaitFor([&] { return dialog->isActiveWindow(); }))
            act(*dialog);
        if (QWidget* open = QApplication::activeModalWidget()) // a check has failed
            open->close();
    });
    watch.start(0);
    pressKey(keys[0]);
    watch.stop();
    QWidget* menu = QApplication::activePopupWidget();
    if (menu) {
        if (opens == Opens::Menu)
            act(*menu);
        if (QWidget* open = QApplication::activePopupWidget())
            open->close();
    }
    if (opens == Opens::Dialog || opens == Opens::Menu) {
        // A desktop gives the focus back to the window behind a dialog; the offscreen platform does not.
        window.activateWindow();
        if (!QTest::qWaitForWindowActive(&window))
            return false;
    }
    return wasDialog == (opens == Opens::Dialog) && (menu != nullptr) == (opens == Opens::Menu);
}

// Whether the key asks the window to close, as the first step to the end of the app.
bool asksToClose(MainWindow& window, const QKeySequence& keys) {
    class Refusal : public QObject {
    public:
        bool eventFilter(QObject* watched, QEvent* event) override {
            if (event->type() != QEvent::Close)
                return QObject::eventFilter(watched, event);
            event->ignore();
            wasAsked = true;
            QCoreApplication::exit();
            return true;
        }
        bool wasAsked = false;
    } refusal;
    window.installEventFilter(&refusal);
    QTimer::singleShot(0, &window, [&] { pressKey(keys[0]); });
    QTimer::singleShot(20'000, &refusal, [] { QCoreApplication::exit(); });
    QApplication::exec();
    return refusal.wasAsked;
}

} // namespace

class ActionsTest : public WindowTest {
    Q_OBJECT

private slots:
    void cleanup() { QGuiApplication::clipboard()->clear(); }

    void eachCaseIsOfAnAction() {
        const MainWindow window;
        for (const Case& each : cases()) {
            QVERIFY2(std::ranges::any_of(window.registry().entries(),
                                         [&](const auto& entry) { return entry.id == each.id; }),
                     each.id);
            for (const QString& place : placesIn(each.places))
                QVERIFY2(placesIn(everywhere).contains(place), qPrintable(place));
        }
    }

    // By each of its keys. The rows come from the table of the app.
    void eachActionWorksOrIsDisabled_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("place");
        QTest::addColumn<int>("key");
        const MainWindow window;
        for (const QString& place : placesIn(everywhere))
            for (const ActionRegistry::Entry& entry : window.registry().entries()) {
                const QList<QKeySequence> keys = entry.action->shortcuts();
                for (int key = 0; key < std::max<int>(static_cast<int>(keys.size()), 1); ++key)
                    QTest::addRow("%s, %s, %s", qPrintable(place), qPrintable(entry.id),
                                  qPrintable(keys.value(key).toString()))
                        << entry.id << place << key;
            }
    }
    void eachActionWorksOrIsDisabled() {
        QFETCH(const QString, id);
        QFETCH(const QString, place);
        bool hasCase = false;
        for (const Case& each : cases())
            if (id == each.id) {
                hasCase = true;
                runCase(each, place);
                if (QTest::currentTestFailed())
                    return;
            }
        QVERIFY2(hasCase, "an action without a case in this file");
    }

    // Those of the menus that are actions themselves, such as colors.
    void eachChoiceOfAMenuWorks() {
        const MainWindow model;
        std::size_t count = 0;
        for (const ActionRegistry::Entry& entry : model.registry().entries()) {
            if (!entry.action->menu())
                continue;
            const QByteArray id = entry.id.toUtf8();
            const qsizetype choices = choicesOf(model, id).size();
            for (qsizetype i = 0; i < choices; ++i, ++count) {
                MainWindow window(everything(), fakeTools());
                QVERIFY(isReady(window));
                goTo(window, "words");
                const QAction* choice = choicesOf(window, id)[i];
                if (choice->isChecked())
                    takeChoice(window, id, i + 1);
                QVERIFY(!choice->isChecked());
                const State before = stateOf(window);
                if (choice->text() == "More Colors…") {
                    takeChoice(window, id, i, &QDialog::reject);
                    QCOMPARE(differences(before, stateOf(window)), QStringList());
                }
                takeChoice(window, id, i, &QDialog::accept);
                const Document changed = window.session().editor().document();
                QVERIFY2(!(changed == before.document), qPrintable(choice->text()));
                QVERIFY2(choice->isChecked() || !choice->isCheckable(), qPrintable(choice->text()));
                press(window, "undo");
                QVERIFY(window.session().editor().document() == before.document);
                press(window, "redo");
                QVERIFY(window.session().editor().document() == changed);
                if (QTest::currentTestFailed())
                    return;
            }
        }
        QVERIFY(count > 0);
    }

private:
    static QList<QAction*> choicesOf(const MainWindow& window, const QByteArray& id) {
        QList<QAction*> result;
        for (const ActionRegistry::Entry& entry : window.registry().entries())
            if (entry.id == QLatin1String(id))
                for (QAction* each : entry.action->menu()->actions())
                    if (!each->isSeparator())
                        result += each;
        return result;
    }
    // By keys. If it opens a dialog, that ends so.
    static void takeChoice(MainWindow& window, const QByteArray& id, qsizetype index,
                           void (QDialog::*end)() = &QDialog::reject) {
        const QKeySequence keys = actionOf(window, id)->shortcut();
        QVERIFY(pressAnd(window, keys, Opens::Menu, [&](QWidget& menu) {
            for (qsizetype i = 0; i <= index; ++i)
                QTest::keyClick(&menu, Qt::Key_Down);
            QTimer::singleShot(0, &window, [end] {
                if (auto* dialog = qobject_cast<QColorDialog*>(QApplication::activeModalWidget())) {
                    dialog->setCurrentColor(QColor(1, 2, 3));
                    (dialog->*end)();
                }
            });
            QTest::keyClick(&menu, Qt::Key_Return);
        }));
    }

    static void runCase(const Case& each, const QString& place) {
        QFETCH(const int, key);
        static const Document document = everything();
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        goTo(window, place);
        QVERIFY(!window.session().editor().undoLabel());
        if (QTest::currentTestFailed())
            return;
        const bool works = placesIn(each.places).contains(place);
        if (works && each.prepare)
            each.prepare(window);

        const QAction* action = actionOf(window, each.id);
        const QList<QAction*> menus = window.menuBar()->actions();
        QVERIFY(std::ranges::any_of(
            menus, [action](const QAction* menu) { return menu->menu()->actions().contains(action); }));
        QVERIFY(action->isVisible());
        QCOMPARE(action->isEnabled(), works);
        const QKeySequence keys = action->shortcuts().value(key);
        QCOMPARE(keys.count(), 1);
        const State before = stateOf(window);
        const auto changes = [&] { return differences(before, stateOf(window)); };
        if (!works) {
            QVERIFY(pressAnd(window, keys, Opens::Nothing, {}));
            QCOMPARE(changes(), QStringList());
            return;
        }
        if (each.opens == Opens::Quits) {
            QVERIFY(asksToClose(window, keys));
            QCOMPARE(changes(), QStringList());
            return;
        }

        // First let go of what it opens.
        if (each.opens != Opens::Nothing) {
            QVERIFY(pressAnd(window, keys, each.opens, [&](QWidget& opened) {
                if (auto* dialog = qobject_cast<QDialog*>(&opened); dialog && each.change)
                    each.change(*dialog);
                QTest::keyClick(&opened, Qt::Key_Escape);
                QVERIFY(!opened.isVisible());
            }));
            QCOMPARE(changes(), QStringList());
        }

        QVERIFY(pressAnd(window, keys, each.opens, [&](QWidget& opened) {
            if (auto* dialog = qobject_cast<QDialog*>(&opened)) {
                if (each.change)
                    each.change(*dialog);
                // Not a slot of QDialog that is public in each class that has its own.
                QVERIFY(QMetaObject::invokeMethod(dialog, "accept"));
            } else { // the second choice, as the first one is what there is
                for (const Qt::Key next : {Qt::Key_Down, Qt::Key_Down, Qt::Key_Return})
                    QTest::keyClick(&opened, next);
            }
        }));
        const QStringList effects = QString(each.effects).split(' ');
        const auto isDone = [&] { // in the background, or at once
            const QStringList now = changes();
            return std::ranges::any_of(effects, [&](const QString& effect) { return now.contains(effect); });
        };
        QVERIFY2(QTest::qWaitFor(isDone, 20'000),
                 qPrintable(changes().join(", ") + ". " + window.statusBar()->currentMessage()));

        const State now = stateOf(window);
        if (now.document == before.document) {
            QVERIFY(now.undo == before.undo && now.redo == before.redo);
            return;
        }
        const bool isUndo = QLatin1String(each.id) == QLatin1String("undo");
        press(window, isUndo ? "redo" : "undo");
        QVERIFY(window.session().editor().document() == before.document);
        press(window, isUndo ? "undo" : "redo");
        QVERIFY(window.session().editor().document() == now.document);
    }
};

QTEST_MAIN(ActionsTest)
#include "actions_test.moc"
