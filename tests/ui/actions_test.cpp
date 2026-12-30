#include "app/action_registry.h"
#include "app/header_bar.h"
#include "app/main_window.h"
#include "ui/action_cases.h"
#include "ui/saved.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMenu>
#include <QMenuBar>
#include <QMetaObject>
#include <QStatusBar>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QWheelEvent>

#include <algorithm>
#include <cstddef>
#include <functional>

// Goes through the table of the actions in every place where the caret can be: there each action has an
// effect that can be seen, or is disabled. An action without a case below fails. What an action makes of the
// document, and each setting of the dialogs, is still there after a save.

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

// A desktop gives the focus back to the window behind a dialog or menu; the offscreen platform does not.
bool goBackTo(MainWindow& window) {
    // Always: on Linux isActiveWindow() is still true when a menu has taken the focus and is gone.
    window.activateWindow();
    QCoreApplication::processEvents(); // else the wait can end on what was true before
    return QTest::qWaitFor([&window] {
        if (!window.isActiveWindow()) // a file that opened meanwhile has a window of its own, in front
            window.activateWindow();
        return window.isActiveWindow();
    });
}

using Act = std::function<void()>; // a key or a click

// Whether a click there reaches the control. QTest::mouseClick() gives it the click in any case.
bool isReachable(const QWidget& control, QPoint place) {
    const QWidget& window = *control.window();
    return control.isVisible() && window.childAt(control.mapTo(&window, place)) == &control;
}

void clickOn(QMenu& menu, QAction* action) {
    // Until the platform has shown it, a menu does not know where it is, or thinks that it is where it was.
    QVERIFY(QTest::qWaitForWindowExposed(&menu) && QTest::qWaitFor([&menu] {
                return menu.frameGeometry().contains(menu.mapToGlobal(menu.rect().center()));
            }));
    // One that is longer than the screen scrolls.
    for (int i = 0; i < 100 && !menu.rect().contains(menu.actionGeometry(action)); ++i) {
        const bool isBelow = menu.actionGeometry(action).bottom() > menu.rect().bottom();
        const QPointF middle = menu.rect().center();
        QWheelEvent turn(middle, menu.mapToGlobal(middle), {}, {0, isBelow ? -120 : 120}, Qt::NoButton, {},
                         Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&menu, &turn);
    }
    const QRect place = menu.actionGeometry(action);
    QVERIFY(!place.isEmpty() && menu.rect().contains(place));
    QTest::mouseMove(&menu, place.center());
    QTest::mouseClick(&menu, Qt::LeftButton, {}, place.center());
}

// Clicks the entry of the menu bar. If it has a menu, that is open then, and nothing else is if it cannot be
// used.
void clickEntry(MainWindow& window, QAction* action) {
    QMenuBar& bar = *window.menuBar();
    const QList<QAction*> all = bar.actions();
    const auto top = std::ranges::find_if(
        all, [action](const QAction* each) { return each->menu()->actions().contains(action); });
    QVERIFY(top != all.end());
    const QRect place = bar.actionGeometry(*top);
    QVERIFY(!place.isEmpty() && bar.rect().contains(place) && isReachable(bar, place.center()));
    QTest::mouseMove(&bar, place.center()); // a menu takes no click where the pointer was when it opened
    QTest::mouseClick(&bar, Qt::LeftButton, {}, place.center());
    QMenu& menu = *(*top)->menu();
    const bool isEnabled = action->isEnabled(); // which the click can change
    clickOn(menu, action);
    if (!isEnabled) {
        QVERIFY(menu.isVisible()); // such a click does nothing at all
        menu.close();
    } else if (const QMenu* choices = action->menu()) {
        QVERIFY(QTest::qWaitFor([choices] { return choices->isVisible(); }));
    }
}

// Presses the key or the button. If that opens a dialog or menu, which has an event loop of its own, `act`
// gets it. Returns whether what opened is what was expected.
bool pressAnd(MainWindow& window, const Act& press, Opens opens, const std::function<void(QWidget&)>& act) {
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
    press();
    watch.stop();
    QWidget* menu = QApplication::activePopupWidget();
    if (menu) {
        if (opens == Opens::Menu)
            act(*menu);
        while (QWidget* open = QApplication::activePopupWidget()) // also those around it
            open->close();
    }
    return goBackTo(window) && wasDialog == (opens == Opens::Dialog) &&
           (menu != nullptr) == (opens == Opens::Menu);
}

void clickButtonOf(QDialog& dialog, QDialogButtonBox::ButtonRole role) {
    const auto* box = dialog.findChild<QDialogButtonBox*>();
    QVERIFY(box);
    const QList<QAbstractButton*> all = box->buttons();
    const auto button =
        std::ranges::find(all, role, [box](QAbstractButton* each) { return box->buttonRole(each); });
    QVERIFY(button != all.end() && isReachable(**button, (*button)->rect().center()) &&
            (*button)->isEnabled());
    QTest::mouseClick(*button, Qt::LeftButton);
}

// CTest runs the rows in parts beside each other: DE_PART of DE_PARTS, from 0. Without these it is all rows.
bool isInThisPart(int row) {
    return row % std::max(qEnvironmentVariableIntValue("DE_PARTS"), 1) ==
           qEnvironmentVariableIntValue("DE_PART");
}

// Whether the key or the click asks the window to close, as the first step to the end of the app.
bool asksToClose(MainWindow& window, const Act& press) {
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
    QTimer::singleShot(0, &window, press);
    QTimer::singleShot(20'000, &refusal, [] { QCoreApplication::exit(); });
    QApplication::exec();
    return goBackTo(window) && refusal.wasAsked;
}

} // namespace

class ActionsTest : public WindowTest {
    Q_OBJECT

private slots:
    void cleanup() {
        QGuiApplication::clipboard()->clear();
        closeOthers();
        testFiles().clear();
        for (const QString& each : recentFiles())
            removeRecentFile(each);
    }

    void eachCaseIsOfAnAction() {
        const MainWindow window(newDocument(), {}, testFiles().tools());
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
        const MainWindow window(newDocument(), {}, testFiles().tools());
        int row = 0;
        for (const QString& place : placesIn(everywhere))
            for (const ActionRegistry::Entry& entry : window.registry().entries()) {
                const QList<QKeySequence> keys = entry.action->shortcuts();
                for (int key = 0; key < std::max<int>(static_cast<int>(keys.size()), 1); ++key)
                    if (isInThisPart(row++))
                        QTest::addRow("%s, %s, %s", qPrintable(place), qPrintable(entry.id),
                                      qPrintable(keys.value(key).toString()))
                            << entry.id << place << key;
            }
    }
    void eachActionWorksOrIsDisabled() {
        QFETCH(const int, key);
        runCases([key](MainWindow& /*window*/, const QAction* action) {
            const QKeySequence keys = action->shortcuts().value(key);
            QCOMPARE(keys.count(), 1);
            pressKey(keys[0]);
        });
    }

    // By a click on its entry in the menu bar, and on its button wherever a bar has one that can be seen.
    void eachActionWorksByMouse_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("place");
        QTest::addColumn<QString>("from");
        MainWindow window(newDocument(), {}, testFiles().tools());
        int row = 0;
        for (const QString& place : placesIn(everywhere))
            for (const ActionRegistry::Entry& entry : window.registry().entries()) {
                QStringList from{"menu bar"};
                if (window.toolbar().widgetForAction(entry.action))
                    from += "toolbar";
                if (place == "header" && window.headerBar().widgetForAction(entry.action))
                    from += "header bar";
                for (const QString& each : from)
                    if (isInThisPart(row++))
                        QTest::addRow("%s, %s, %s", qPrintable(place), qPrintable(entry.id), qPrintable(each))
                            << entry.id << place << each;
            }
    }
    void eachActionWorksByMouse() {
        QFETCH(const QString, from);
        const auto click = [from](MainWindow& window, QAction* action) {
            if (from == "menu bar") {
                clickEntry(window, action);
                return;
            }
            const QToolBar& bar =
                from == "toolbar" ? static_cast<QToolBar&>(window.toolbar()) : window.headerBar();
            QWidget* button = bar.widgetForAction(action);
            QVERIFY(isReachable(*button, button->rect().center()));
            QTest::mouseClick(button, Qt::LeftButton);
        };
        runCases(click, true);
    }

    // Those of the menus that are actions themselves, such as colors.
    void eachChoiceOfAMenuWorks() {
        if (!isInThisPart(0))
            return;
        const MainWindow model(newDocument(), {}, testFiles().tools());
        std::size_t count = 0;
        for (const ActionRegistry::Entry& entry : model.registry().entries()) {
            if (!entry.action->menu())
                continue;
            const QByteArray id = entry.id.toUtf8();
            const qsizetype choices = choicesOf(model, id).size();
            for (qsizetype i = 0; i < choices; ++i, ++count) {
                MainWindow window(everything(), fakeTools(), testFiles().tools());
                QVERIFY(isReady(window));
                const auto found = std::ranges::find(cases(), entry.id, &Case::id);
                QVERIFY(found != cases().end());
                const QStringList places = placesIn(found->places);
                goTo(window, places.contains("words") ? "words" : places.first());
                if (found->prepare)
                    found->prepare(window);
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
                survivesASave(changed);
                if (QTest::currentTestFailed())
                    return;
            }
        }
        QVERIFY(count > 0);
    }

    // Of the dialogs that change the document, one after the other.
    void eachSettingSurvivesASave_data() {
        QTest::addColumn<QString>("id");
        for (const Case& each : cases())
            if (each.opens == Opens::Dialog && QString(each.effects).contains("document") &&
                QLatin1String(each.id) != QLatin1String("insertImage")) // which asks for a file
                QTest::addRow("%s", each.id) << each.id;
    }
    void eachSettingSurvivesASave() {
        QFETCH(const QString, id);
        const auto found = std::ranges::find(cases(), id, &Case::id);
        const bool isOfTable = id == "tableProperties";
        MainWindow window(everything(), fakeTools(), testFiles().tools());
        QVERIFY(isReady(window));
        const QStringList places = placesIn(found->places);
        goTo(window, places.contains("words") ? "words" : places.first());
        if (isOfTable)
            press(window, "selectTable"); // else there are no lines between cells
        const Document before = window.session().editor().document();
        int count = 1;
        for (int i = 0; i < count; ++i) {
            if (!isInThisPart(i) && i > 0) // the first one tells how many there are
                continue;
            QString name;
            QVERIFY(inDialog<QDialog>(window, found->id, [&](QDialog& dialog) {
                if (id == "styles") // else there is none that can have another name
                    found->change(dialog);
                const std::vector<Setting> all = settingsOf(dialog);
                count = static_cast<int>(all.size());
                QVERIFY(i < count);
                name = all.at(static_cast<std::size_t>(i)).name;
                change(dialog, all[static_cast<std::size_t>(i)]);
                QVERIFY(QMetaObject::invokeMethod(&dialog, "accept"));
                QVERIFY2(!dialog.isVisible(), qPrintable(name));
            }));
            const Document changed = window.session().editor().document();
            QVERIFY2(!(changed == before), qPrintable(name));
            survivesASave(changed);
            if (id == "font" || id == "paragraph")
                survivesASave(withStyleOfTheFirst(changed));
            if (QTest::currentTestFailed()) {
                qInfo("%s", qPrintable(name));
                return;
            }
            press(window, "undo");
            QVERIFY(window.session().editor().document() == before);
        }
    }

    void eachStyleOfTheToolbarSurvivesASave() {
        if (!isInThisPart(1))
            return;
        MainWindow window(everything(), fakeTools(), testFiles().tools());
        QVERIFY(isReady(window));
        goTo(window, "words");
        const Document before = window.session().editor().document();
        const int count = boxOf(window, "style").count();
        QVERIFY(count > 1);
        for (int i = 0; i < count; ++i) {
            QComboBox& box = boxOf(window, "style");
            const QString name = box.itemText(i);
            if (name.isEmpty() || i == box.currentIndex()) // a line between two kinds
                continue;
            box.setCurrentIndex(i);
            Q_EMIT box.activated(i);
            const Document changed = window.session().editor().document();
            QVERIFY2(!(changed == before), qPrintable(name));
            survivesASave(changed);
            if (QTest::currentTestFailed()) {
                qInfo("%s", qPrintable(name));
                return;
            }
            press(window, "undo");
            QVERIFY(window.session().editor().document() == before);
        }
    }

private:
    // The look of the selected words, and of their paragraph, as a style.
    static Document withStyleOfTheFirst(Document document) {
        const Paragraph& first = *std::get<Ref<Paragraph>>(document.stories->body()->blocks.at(0));
        StyleSheet sheet = *document.styles;
        Style made;
        made.id = "Made";
        made.name = u"Made";
        made.custom = true;
        made.paragraph = first.props;
        made.run = first.runs.at(first.runs.size() > 1 ? 1 : 0).props;
        sheet.styles.push_back(ref(std::move(made)));
        document.styles = ref(std::move(sheet));
        return document;
    }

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
        QVERIFY(pressAnd(
            window, [&keys] { pressKey(keys[0]); }, Opens::Menu,
            [&](QWidget& menu) {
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

    using Trigger = std::function<void(MainWindow&, QAction*)>;

    // Goes on by the mouse too, or by keys.
    static void runCases(const Trigger& trigger, bool isByMouse = false) {
        QFETCH(const QString, id);
        QFETCH(const QString, place);
        bool hasCase = false;
        for (const Case& each : cases())
            if (id == each.id) {
                hasCase = true;
                runCase(each, place, trigger, isByMouse);
                if (QTest::currentTestFailed())
                    return;
            }
        QVERIFY2(hasCase, "an action without a case in this file");
    }

    static void runCase(const Case& each, const QString& place, const Trigger& trigger, bool isByMouse) {
        static const Document document = everything();
        MainWindow window(document, fakeTools(), testFiles().tools());
        QVERIFY(isReady(window));
        goTo(window, place);
        QVERIFY(!window.session().editor().undoLabel());
        if (QTest::currentTestFailed())
            return;
        const bool works = placesIn(each.places).contains(place);
        if (works && each.prepare)
            each.prepare(window);

        QAction* action = actionOf(window, each.id);
        const Act press = [&] { trigger(window, action); };
        const QList<QAction*> menus = window.menuBar()->actions();
        QVERIFY(std::ranges::any_of(
            menus, [action](const QAction* menu) { return menu->menu()->actions().contains(action); }));
        QVERIFY(action->isVisible());
        QCOMPARE(action->isEnabled(), works);
        const State before = stateOf(window);
        const auto changes = [&] { return differences(before, stateOf(window)); };
        if (!works) {
            QVERIFY(pressAnd(window, press, Opens::Nothing, {}));
            QCOMPARE(changes(), QStringList());
            return;
        }
        if (each.opens == Opens::Quits) {
            QVERIFY(asksToClose(window, press));
            QCOMPARE(changes(), QStringList());
            return;
        }

        // First let go of what it opens.
        if (each.opens != Opens::Nothing) {
            QVERIFY(pressAnd(window, press, each.opens, [&](QWidget& opened) {
                auto* dialog = qobject_cast<QDialog*>(&opened);
                if (dialog && each.change)
                    each.change(*dialog);
                if (dialog && isByMouse)
                    clickButtonOf(*dialog, QDialogButtonBox::RejectRole);
                else
                    QTest::keyClick(&opened, Qt::Key_Escape);
                QVERIFY(!opened.isVisible());
            }));
            QCOMPARE(changes(), QStringList());
        }

        QVERIFY(pressAnd(window, press, each.opens, [&](QWidget& opened) {
            if (auto* dialog = qobject_cast<QDialog*>(&opened)) {
                if (each.change)
                    each.change(*dialog);
                if (isByMouse)
                    clickButtonOf(*dialog, QDialogButtonBox::AcceptRole);
                else // Not a slot of QDialog that is public in each class that has its own.
                    QVERIFY(QMetaObject::invokeMethod(dialog, "accept"));
            } else if (auto* menu = qobject_cast<QMenu*>(&opened); menu && isByMouse) {
                clickOn(*menu, menu->actions().at(1)); // the second choice, as the first one is what there is
            } else {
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
            if (now.look != before.look && !isByMouse) { // which only what is typed next shows
                type(window, "x");
                survivesASave(window.session().editor().document());
            }
            return;
        }
        const bool isUndo = QLatin1String(each.id) == QLatin1String("undo");
        de::test::press(window, isUndo ? "redo" : "undo");
        QVERIFY(window.session().editor().document() == before.document);
        de::test::press(window, isUndo ? "undo" : "redo");
        QVERIFY(window.session().editor().document() == now.document);
        if (!isByMouse) // once is enough
            survivesASave(now.document);
    }
};

QTEST_MAIN(ActionsTest)
#include "actions_test.moc"
