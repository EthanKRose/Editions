#include "app/action_registry.h"
#include "app/format_toolbar.h"
#include "app/icons.h"
#include "ui/controls.h"

#include <QAbstractItemView>
#include <QGuiApplication>
#include <QIcon>
#include <QInputMethodEvent>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStatusBar>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

constexpr const char* buttons[] = {
    "copyFormat", "clearFormat",  "bold",           "italic",     "underline",  "textColor",
    "highlight",  "alignLeft",    "alignCenter",    "alignRight", "justify",    "lineSpacing",
    "bulletList", "numberedList", "multilevelList", "indentLess", "indentMore", "insertImage"};

// How different the colors of the pixels are that an icon draws from the ground, at the most.
double contrastOf(const QIcon& icon, const QColor& ground, double pixels) {
    const QImage image = icon.pixmap(QSize(20, 20), pixels).toImage().convertToFormat(QImage::Format_ARGB32);
    double most = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (const QColor ink = image.pixelColor(x, y); ink.alpha() > 200)
                most = std::max(most, std::abs(static_cast<double>(ink.lightnessF() - ground.lightnessF())));
    return most;
}

void compose(MainWindow& window, const QString& text) {
    QInputMethodEvent event(text, {});
    QCoreApplication::sendEvent(&window.canvas(), &event);
}

} // namespace

class ToolbarTest : public WindowTest {
    Q_OBJECT

private slots:
    // ---- What there is ----

    void allControlsHaveNamesAndIcons() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        for (const char* name : {"style", "font", "size"}) {
            QVERIFY(!boxOf(window, name).accessibleName().isEmpty());
            QVERIFY(boxOf(window, name).isVisible());
        }
        for (const char* id : buttons) {
            QToolButton* button = buttonOf(window, id);
            QVERIFY2(button, id);
            QVERIFY2(!button->icon().isNull(), id);
            const auto* seen = QAccessible::queryAccessibleInterface(button);
            QVERIFY2(!seen->text(QAccessible::Name).isEmpty() && !seen->text(QAccessible::Name).contains('&'),
                     id);
            QVERIFY2(button->toolTip().contains(
                         actionOf(window, id)->shortcut().toString(QKeySequence::NativeText)),
                     id);
        }
        QVERIFY(!actionOf(window, "image")->icon().isNull());
    }

    void allFitsIntoTheWindow() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        for (const char* id : buttons)
            QVERIFY2(buttonOf(window, id)->isVisible(), id);
    }

    void iconsCanBeReadInLightAndDarkMode_data() {
        QTest::addColumn<bool>("isDark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }
    void iconsCanBeReadInLightAndDarkMode() {
        QFETCH(bool, isDark);
        const QPalette before = QGuiApplication::palette();
        const auto restore = qScopeGuard([&before] { QApplication::setPalette(before); });
        const QColor ground = isDark ? QColor(40, 40, 40) : QColor(240, 240, 240);
        QApplication::setPalette(QPalette(ground));
        MainWindow window(styledText({{"", u"one"}}));
        for (const char* id : buttons)
            for (const double pixels : {1.0, 1.25, 1.5, 2.0}) {
                const QIcon icon = buttonOf(window, id)->icon();
                QCOMPARE(icon.pixmap(QSize(20, 20), pixels).width(), qRound(20 * pixels));
                QVERIFY2(contrastOf(icon, ground, pixels) > 0.6, id);
            }
    }

    // ---- What it shows ----

    void theLookAtTheCaretIsShown() {
        MainWindow window(styledText({{"Title", u"one"}, {"", u"two"}}));
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        QCOMPARE(boxOf(window, "style").currentText(), QString("Title"));
        QCOMPARE(boxOf(window, "font").currentText(), QString("Arial"));
        QCOMPARE(boxOf(window, "size").currentText(), QString("22"));
        QVERIFY(isOn(window, "bold") && isOn(window, "alignLeft"));
        click(window, at(2, 1));
        QCOMPARE(boxOf(window, "style").currentText(), QString("Normal"));
        QCOMPARE(boxOf(window, "size").currentText(), QString("11"));
        QVERIFY(!isOn(window, "bold"));
    }

    void whatIsMixedIsBlank() {
        MainWindow window(styledText({{"Title", u"one"}, {"", u"two"}}));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QCOMPARE(boxOf(window, "style").currentText(), QString());
        QCOMPARE(boxOf(window, "size").currentText(), QString());
        QCOMPARE(boxOf(window, "font").currentText(), QString("Arial")); // the same in both
        QVERIFY(!isOn(window, "bold"));
        press(window, "alignCenter");
        click(window, at(1, 1));
        press(window, "alignRight");
        press(window, "selectAll");
        for (const char* id : {"alignLeft", "alignCenter", "alignRight", "justify"})
            QVERIFY2(!isOn(window, id), id);
        press(window, "undo");
        press(window, "selectAll");
        QVERIFY(isOn(window, "alignCenter"));
    }

    void aStyleThatIsNotOfferedIsStillShown() {
        MainWindow window(styledText({{"Header", u"one"}, {"", u"two"}}));
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        QCOMPARE(boxOf(window, "style").currentText(), QString("Header"));
        click(window, at(2, 1));
        QCOMPARE(boxOf(window, "style").findText("Header"), -1);
        QVERIFY(boxOf(window, "style").findText("Heading 1") >= 0);
    }

    // The look of all of a long document takes time, so it comes when it is ready.
    void theLookOfALongSelectionComesLater() {
        MainWindow window(manyPages(300), fakeTools());
        QVERIFY(isReady(window));
        press(window, "bold"); // for the caret
        press(window, "selectAll");
        QTRY_VERIFY(!isOn(window, "bold"));
        press(window, "bold");
        QTRY_VERIFY(isOn(window, "bold"));
        press(window, "alignCenter");
        press(window, "undo");
        press(window, "undo");
        press(window, "italic");
        QTRY_VERIFY(isOn(window, "italic") && !isOn(window, "bold") && isOn(window, "alignLeft"));
        press(window, "bold"); // and then it is closed
    }

    // ---- What is used changes only its own property ----

    void aFontIsApplied() {
        MainWindow window(styledText({{"", u"one two"}, {"Title", u"three"}}));
        QVERIFY(isReady(window));
        select(window, at(1, 4), at(2, 5));
        enterInto(window, "font", "Courier New");
        QVERIFY(window.canvas().hasFocus());
        QCOMPARE(lookAt(window, 0, 0).fontAscii, std::u16string(u"Arial"));
        for (const auto& [index, offset] : {std::pair(0U, 4U), std::pair(1U, 0U)}) {
            const RunProps look = lookAt(window, index, offset);
            for (const auto font : {&RunProps::fontAscii, &RunProps::fontHighAnsi, &RunProps::fontEastAsia,
                                    &RunProps::fontComplex})
                QCOMPARE(look.*font, std::u16string(u"Courier New"));
        }
        QCOMPARE(lookAt(window, 0, 4).size, fromPoints(11));
        QCOMPARE(lookAt(window, 1, 0).size, fromPoints(22));
        QCOMPARE(boxOf(window, "font").currentText(), QString("Courier New"));
        QCOMPARE(boxOf(window, "size").currentText(), QString());
        QCOMPARE(selection(window), (Selection{at(1, 4), at(2, 5)}));
        press(window, "undo"); // one step
        QCOMPARE(boxOf(window, "font").currentText(), QString("Arial"));
        QVERIFY(!window.session().editor().undoLabel());
    }

    // The look of a long selection comes later, so the box can still show that of the text before.
    void aFontIsAppliedOverALookThatIsOutOfDate() {
        std::vector<Block> list;
        for (std::uint64_t i = 1; i <= 2000; ++i) {
            Paragraph each = p(u"line");
            each.id = {i};
            if (i > 1)
                each.runs.front().props = ref(only(&RunProps::fontAscii, std::u16string(u"Times")));
            list.push_back(block(std::move(each)));
        }
        MainWindow window(withBody(defaultDocument(PageSize::A4), BlockList(list)), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 0));
        QCOMPARE(boxOf(window, "font").currentText(), QString("Arial"));
        select(window, at(1, 0), at(2000, 4));
        QLineEdit& line = *boxOf(window, "font").lineEdit();
        line.setText("Arial");
        QTest::keyClick(&line, Qt::Key_Return); // before the event loop can bring the new look
        QCOMPARE(lookAt(window, 1999, 0).fontAscii, std::u16string(u"Arial"));
    }

    void aSizeIsApplied_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<double>("points"); // 0: refused
        QTest::newRow("whole") << "14" << 14.0;
        QTest::newRow("point") << "10.5" << 10.5;
        QTest::newRow("comma") << "10,5" << 10.5;
        QTest::newRow("spaces") << " 9 " << 9.0;
        QTest::newRow("between two") << "10.3" << 10.5; // files know half points only
        QTest::newRow("largest") << "1638" << 1638.0;
        for (const char* bad : {"", "0", "-5", "0.2", "1639", "99999999999999999999", "abc", "12pt", "1e3",
                                "1,638.5", "1.2.3", "nan", "inf", "."})
            QTest::newRow(*bad ? bad : "empty") << bad << 0.0;
    }
    void aSizeIsApplied() {
        QFETCH(QString, typed);
        QFETCH(double, points);
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        enterInto(window, "size", typed);
        QCOMPARE(lookAt(window, 0, 0).size, fromPoints(points > 0 ? points : 11));
        QCOMPARE(lookAt(window, 0, 0).sizeComplex, fromPoints(points > 0 ? points : 11));
        QCOMPARE(window.session().editor().isModified(), points > 0);
        if (points > 0) {
            QVERIFY(window.canvas().hasFocus());
            return;
        }
        QCOMPARE(window.statusBar()->currentMessage(), QString("The size must be a number from 1 to 1638."));
        QVERIFY(boxOf(window, "size").lineEdit()->hasFocus()); // to try again
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QVERIFY(window.canvas().hasFocus());
        QCOMPARE(boxOf(window, "size").currentText(), QString("11"));
    }

    void aSizeIsChosenFromTheList() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QComboBox& box = boxOf(window, "size");
        QVERIFY(box.findText("24") >= 0);
        box.setCurrentIndex(box.findText("24"));
        Q_EMIT box.activated(box.currentIndex());
        QCOMPARE(lookAt(window, 0, 0).size, fromPoints(24));
        QVERIFY(window.canvas().hasFocus());
    }

    void aStyleIsApplied() {
        MainWindow window(styledText({{"", u"one"}, {"", u"two"}}));
        QVERIFY(isReady(window));
        click(window, at(2, 1));
        QComboBox& box = boxOf(window, "style");
        const int heading = box.findText("Heading 2");
        QVERIFY(heading >= 0);
        box.setCurrentIndex(heading);
        Q_EMIT box.activated(heading);
        QVERIFY(window.canvas().hasFocus());
        QVERIFY(!paragraph(window, 0)->props->style);
        QCOMPARE(paragraph(window, 1)->props->style, StyleId("Heading2"));
        QCOMPARE(box.currentText(), QString("Heading 2"));
    }

    void withNothingSelectedItIsForTheNextText() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        click(window, at(1, 3));
        enterInto(window, "font", "Courier New");
        enterInto(window, "size", "20");
        clickButton(window, "bold");
        choiceOf(window, "textColor", "Red")->trigger();
        QVERIFY(!window.session().editor().isModified());
        QCOMPARE(boxOf(window, "size").currentText(), QString("20"));
        QVERIFY(isOn(window, "bold"));
        type(window, "x");
        const RunProps look = lookAt(window, 0, 3);
        QCOMPARE(look.fontAscii, std::u16string(u"Courier New"));
        QCOMPARE(look.size, fromPoints(20));
        QCOMPARE(look.bold, true);
        QVERIFY(!look.color.value_or(Color{}).automatic);
        QCOMPARE(lookAt(window, 0, 0).size, fromPoints(11));
    }

    void colorsAndHighlights() {
        MainWindow window(styledText({{"Title", u"one"}, {"", u"two"}}));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        choiceOf(window, "textColor", "Blue")->trigger();
        QCOMPARE(lookAt(window, 0, 0).color, lookAt(window, 1, 0).color);
        QVERIFY(!lookAt(window, 0, 0).color.value_or(Color{}).automatic);
        QCOMPARE(lookAt(window, 0, 0).size, fromPoints(22)); // the rest stays
        QVERIFY(choiceOf(window, "textColor", "Blue")->isChecked());
        choiceOf(window, "highlight", "Yellow")->trigger();
        QCOMPARE(lookAt(window, 1, 0).highlight, Highlight::Yellow);
        QVERIFY(window.canvas().hasFocus());
        choiceOf(window, "textColor", "Automatic")->trigger();
        QCOMPARE(lookAt(window, 1, 0).color, Color{});
        choiceOf(window, "highlight", "None")->trigger();
        QCOMPARE(lookAt(window, 1, 0).highlight, Highlight::None);
    }

    void lineSpacingByMenu() {
        MainWindow window(styledText({{"", u"one"}, {"", u"two"}}));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        for (const auto& [name, value] : {std::pair("Single", 240), std::pair("1.15", 276),
                                          std::pair("1.5", 360), std::pair("Double", 480)}) {
            choiceOf(window, "lineSpacing", name)->trigger();
            QCOMPARE(propsAt(window, 0).lineSpacing, (LineSpacing{LineSpacingRule::Multiple, value}));
            QCOMPARE(propsAt(window, 1).lineSpacing, (LineSpacing{LineSpacingRule::Multiple, value}));
            QVERIFY(choiceOf(window, "lineSpacing", name)->isChecked());
        }
        QVERIFY(!choiceOf(window, "lineSpacing", "Single")->isChecked());
        QVERIFY(window.canvas().hasFocus());
    }

    void indentAndClear() {
        MainWindow window(styledText({{"", u"one"}, {"Title", u"two"}}));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        clickButton(window, "indentMore");
        clickButton(window, "indentMore");
        clickButton(window, "indentLess");
        QCOMPARE(propsAt(window, 1).indentStart, fromPoints(36));
        clickButton(window, "italic");
        clickButton(window, "clearFormat");
        QCOMPARE(propsAt(window, 1).indentStart, Emu{0});
        QCOMPARE(lookAt(window, 0, 0).italic, false);
        QCOMPARE(lookAt(window, 1, 0).size, fromPoints(22)); // of the style, which stays
    }

    // ---- The keyboard ----

    void aControlUsedWhileComposingCommitsFirst_data() {
        QTest::addColumn<QString>("control");
        for (const char* each :
             {"bold", "font", "style", "textColor", "bulletList", "clearFormat", "copyFormat"})
            QTest::newRow(each) << each;
    }
    void aControlUsedWhileComposingCommitsFirst() {
        QFETCH(QString, control);
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        click(window, at(1, 3));
        compose(window, "xy");
        QVERIFY(window.canvas().isComposing());
        if (control == "font") {
            enterInto(window, "font", "Courier New");
        } else if (control == "style") {
            QComboBox& box = boxOf(window, "style");
            box.setCurrentIndex(box.findText("Title"));
            Q_EMIT box.activated(box.currentIndex());
        } else if (control == "textColor") {
            choiceOf(window, "textColor", "Red")->trigger();
        } else {
            clickButton(window, control.toUtf8());
        }
        QVERIFY(!window.canvas().isComposing());
        QVERIFY(window.canvas().hasFocus());
        QCOMPARE(textOf(window), QString("onexy"));
    }

    void theToolbarIsReachedByKeyAndLeftByEscape() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        press(window, "goToToolbar");
        QVERIFY(boxOf(window, "style").hasFocus());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        QVERIFY(boxOf(window, "font").hasFocus() || boxOf(window, "font").lineEdit()->hasFocus());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        QVERIFY(boxOf(window, "size").lineEdit()->hasFocus());
        QTest::keyClicks(QApplication::focusWidget(), "72");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QVERIFY(window.canvas().hasFocus());
        QCOMPARE(boxOf(window, "size").currentText(), QString("11"));
        QVERIFY(!window.session().editor().isModified());
        press(window, "goToToolbar");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QVERIFY(window.canvas().hasFocus());
    }

    void escapeInAListClosesIt() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        for (const char* name : {"style", "font", "size"}) {
            QComboBox& box = boxOf(window, name);
            box.setFocus();
            box.showPopup();
            QTRY_VERIFY(box.view()->isVisible());
            QTest::keyClick(box.view(), Qt::Key_Down);
            QTest::keyClick(box.view(), Qt::Key_Escape);
            QTRY_VERIFY(!box.view()->isVisible());
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
            QVERIFY(window.canvas().hasFocus());
        }
        QVERIFY(!window.session().editor().isModified());
        QCOMPARE(boxOf(window, "size").currentText(), QString("11"));
    }

    // What is typed and left without Enter is given up.
    void aBoxThatIsLeftShowsTheLookAgain() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        QLineEdit& field = *boxOf(window, "font").lineEdit();
        QTest::mouseClick(&field, Qt::LeftButton);
        field.selectAll();
        QTest::keyClicks(&field, "Zzz");
        click(window, at(1, 1));
        QCOMPARE(boxOf(window, "font").currentText(), QString("Arial"));
        press(window, "selectAll");
        QTest::mouseClick(boxOf(window, "size").lineEdit(), Qt::LeftButton);
        boxOf(window, "size").lineEdit()->selectAll();
        QTest::keyClicks(boxOf(window, "size").lineEdit(), "72"); // which is in the list
        click(window, at(1, 1));
        QCOMPARE(boxOf(window, "size").currentText(), QString("11"));
        QVERIFY(!window.session().editor().isModified());
    }

    void buttonsWorkByKey() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        for (const char* id : {"bulletList", "numberedList", "multilevelList"}) {
            press(window, id);
            QVERIFY2(isOn(window, id), id);
        }
        press(window, "multilevelList");
        QVERIFY(!isOn(window, "multilevelList"));
        press(window, "indentMore");
        QCOMPARE(propsAt(window, 0).indentStart, fromPoints(36));
        press(window, "indentLess");
        QCOMPARE(propsAt(window, 0).indentStart, Emu{0});
    }

    // A menu of choices opens at the caret, where the eyes are.
    void choicesOpenByKey() {
        MainWindow window(styledText({{"", u"one"}}));
        QVERIFY(isReady(window));
        press(window, "selectAll");
        for (const char* id : {"textColor", "highlight", "lineSpacing"}) {
            press(window, id);
            QMenu* menu = actionOf(window, id)->menu();
            QTRY_VERIFY2(menu->isVisible(), id);
            QTest::keyClick(menu, Qt::Key_Down);
            QTest::keyClick(menu, Qt::Key_Down);
            QTest::keyClick(menu, Qt::Key_Return);
            QVERIFY(!menu->isVisible());
            QVERIFY(window.session().editor().isModified());
            press(window, "undo");
        }
    }

    // ---- Painting a format ----

    void aFormatIsPaintedOnce() {
        MainWindow window(styledText({{"Title", u"one"}, {"", u"two three"}, {"", u"four"}}));
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        clickButton(window, "copyFormat");
        QVERIFY(isOn(window, "copyFormat"));
        QVERIFY(window.canvas().viewport()->cursor().shape() != Qt::IBeamCursor);
        doubleClick(window, at(2, 1)); // selects a word
        QCOMPARE(lookAt(window, 1, 0).size, fromPoints(22));
        QCOMPARE(lookAt(window, 1, 5).size, fromPoints(11));
        QVERIFY(!isOn(window, "copyFormat"));
        QVERIFY(window.canvas().viewport()->cursor().shape() == Qt::IBeamCursor);
        doubleClick(window, at(3, 1));
        QCOMPARE(lookAt(window, 2, 0).size, fromPoints(11));
        press(window, "undo");
        QCOMPARE(lookAt(window, 1, 0).size, fromPoints(11));
    }

    void aFormatIsPaintedUntilEscape() {
        MainWindow window(styledText({{"Title", u"one"}, {"", u"two"}, {"", u"four"}, {"", u"six"}}));
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        QTest::mouseDClick(buttonOf(window, "copyFormat"), Qt::LeftButton);
        QVERIFY(isOn(window, "copyFormat"));
        doubleClick(window, at(2, 1));
        doubleClick(window, at(3, 1));
        QVERIFY(isOn(window, "copyFormat"));
        QCOMPARE(lookAt(window, 1, 0).size, fromPoints(22));
        QCOMPARE(lookAt(window, 2, 0).size, fromPoints(22));
        press(window, Qt::Key_Escape);
        QVERIFY(!isOn(window, "copyFormat"));
        doubleClick(window, at(4, 1));
        QCOMPARE(lookAt(window, 3, 0).size, fromPoints(11));
    }

    void aSecondClickPutsTheBrushAway() {
        MainWindow window(styledText({{"Title", u"one"}, {"", u"two"}}));
        QVERIFY(isReady(window));
        clickButton(window, "copyFormat");
        clickButton(window, "copyFormat");
        QVERIFY(!isOn(window, "copyFormat"));
        doubleClick(window, at(2, 1));
        QVERIFY(!window.session().editor().isModified());
    }

    void aFormatIsPaintedByKey() {
        MainWindow window(styledText({{"Title", u"one"}, {"", u"two"}, {"", u"four"}}));
        QVERIFY(isReady(window));
        QVERIFY(!actionOf(window, "pasteFormat")->isEnabled());
        press(window, "copyFormat");
        QVERIFY(actionOf(window, "pasteFormat")->isEnabled());
        for (const std::uint64_t block : {2U, 3U}) { // as often as wanted
            select(window, at(block, 0), at(block, 3));
            press(window, "pasteFormat");
            QVERIFY(!isOn(window, "copyFormat")); // the mouse selects as usual again
            QCOMPARE(lookAt(window, block - 1, 0).size, fromPoints(22));
        }
    }
};

QTEST_MAIN(ToolbarTest)
#include "toolbar_test.moc"
