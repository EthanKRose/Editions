#include "app/columns_dialog.h"
#include "app/number_text.h"
#include "app/table_dialog.h"
#include "core/commands/sections.h"
#include "ui/controls.h"

#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QSpinBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QToolTip>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

// The controls for columns, breaks and merged cells: menus, dialogs and the context menu.

using namespace de;
using namespace de::test;

namespace {

// A paragraph, a table of two by two cells, and a paragraph: the indexes 0 to 5.
Document withTable() {
    return withBody(defaultDocument(PageSize::A4),
                    Numberer(1).list(blocks(p(u"before"),
                                            table(row(cell(p(u"one")), cell(p(u"two"))),
                                                  row(cell(p(u"three")), cell(p(u"four")))),
                                            p(u"after"))));
}

const Document& documentOf(MainWindow& window) { return window.session().editor().document(); }

void caretIn(MainWindow& window, std::size_t index) {
    const BlockId id = paragraph(window, index)->id;
    // By the canvas, which then knows where the caret is.
    QVERIFY(window.canvas().run([id](const EditContext&) {
        Transaction result;
        result.selectionAfter = Selection{{id, 1}, {id, 1}};
        return result;
    }));
}

const Table& tableOf(MainWindow& window) {
    return *std::get<Ref<Table>>(documentOf(window).stories->body()->blocks.at(1));
}

SectionProps sectionOf(MainWindow& window, std::size_t index) {
    return *sectionsOf(documentOf(window)).at(index).props;
}

// Whether the dialog says something with these words.
bool says(const QDialog& dialog, const char* words) {
    const QList<QLabel*> all = dialog.findChildren<QLabel*>();
    return std::ranges::any_of(all, [words](const QLabel* each) {
        return each->isVisible() && each->text().contains(QLatin1String(words));
    });
}

// The menu that opens for this event, its entries, and then it is closed again.
template <class Act>
bool inContextMenu(MainWindow& window, QContextMenuEvent::Reason reason, QPoint at, const Act& act) {
    QContextMenuEvent event(reason, at, window.canvas().viewport()->mapToGlobal(at));
    QCoreApplication::sendEvent(window.canvas().viewport(), &event);
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    if (!menu)
        return false;
    act(*menu);
    menu->close();
    return true;
}

QPoint caretPlace(MainWindow& window) {
    return window.canvas().inputMethodQuery(Qt::ImCursorRectangle).toRect().center();
}

} // namespace

class LayoutCommandsTest : public WindowTest {
    Q_OBJECT

private slots:
    void eachBreakIsInsertedAndUndoneInOneStep() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        const Document before = documentOf(window);

        press(window, "columnBreak");
        QVERIFY(window.session().editor().undoLabel() == UndoLabel::InsertColumnBreak);
        press(window, "undo");
        QVERIFY(documentOf(window) == before);

        for (const auto& [id, start] : {std::pair{"sectionBreak", SectionStart::NextPage},
                                        std::pair{"sectionBreakContinuous", SectionStart::Continuous},
                                        std::pair{"sectionBreakEven", SectionStart::EvenPage},
                                        std::pair{"sectionBreakOdd", SectionStart::OddPage}}) {
            caretIn(window, 0);
            press(window, id);
            QCOMPARE(sectionsOf(documentOf(window)).size(), std::size_t{2});
            QVERIFY2(sectionOf(window, 1).start.value_or(SectionStart::NextPage) == start, id);
            press(window, "undo");
            QVERIFY2(documentOf(window) == before, id);
        }
    }

    void breaksCannotBeUsedInATable() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 1);
        for (const char* id :
             {"columnBreak", "sectionBreak", "sectionBreakContinuous", "sectionBreakEven", "sectionBreakOdd"})
            QVERIFY2(!actionOf(window, id)->isEnabled(), id);
    }

    void theDialogGivesColumnsOfEqualWidth() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        const Document before = documentOf(window);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            QVERIFY(!field<QLineEdit>(dialog, "Space between columns").isEnabled()); // one column has none
            QVERIFY(!field<QTableWidget>(dialog, "Widths of the columns").isEnabled());
            fill(dialog, "Number of columns", "3");
            click(dialog, "Line between");
            dialog.accept();
        }));
        QCOMPARE(sectionOf(window, 0).columnCount.value_or(1), 3U);
        QVERIFY(sectionOf(window, 0).columnSeparator.value_or(false));
        QVERIFY(!sectionOf(window, 0).unequalColumns);
        QVERIFY(window.session().editor().undoLabel() == UndoLabel::Columns);
        press(window, "undo");
        QVERIFY(documentOf(window) == before);
    }

    void theDialogGivesColumnsOfOwnWidths() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            fill(dialog, "Number of columns", "2");
            click(dialog, "Equal width");
            auto& widths = field<QTableWidget>(dialog, "Widths of the columns");
            QVERIFY(widths.isEnabled());
            QCOMPARE(widths.rowCount(), 2);
            widths.item(0, 0)->setText(numberText(static_cast<double>(fromPoints(100)) / usualUnit().emu));
            dialog.accept();
        }));
        const SectionProps section = sectionOf(window, 0);
        const std::vector<Column> own = section.unequalColumns.value_or(std::vector<Column>());
        QCOMPARE(own.size(), std::size_t{2});
        QVERIFY(std::abs(own.front().width - fromPoints(100)) < fromPoints(1));
    }

    // And opened again it shows them, and OK alone changes nothing.
    void theDialogShowsTheColumnsThatAreThere() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        QVERIFY(window.canvas().run([](const EditContext& context) {
            return setColumns(
                context, {.count = 2, .unequal = {{fromPoints(100), fromPoints(20)}, {fromPoints(200), 0}}},
                SectionScope::Selected);
        }));
        const Document before = documentOf(window);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            QCOMPARE(field<QLineEdit>(dialog, "Number of columns").text(), QString("2"));
            QCOMPARE(field<QTableWidget>(dialog, "Widths of the columns").item(0, 0)->text(),
                     numberText(static_cast<double>(fromPoints(100)) / usualUnit().emu));
            dialog.accept();
        }));
        QVERIFY(documentOf(window) == before);
        QVERIFY(window.session().editor().undoLabel() == UndoLabel::Columns); // still the one before
    }

    void columnsAreForThisSectionOrTheWholeDocument() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        press(window, "sectionBreak");
        for (const auto& [scope, inSecond] :
             {std::pair{"This section", 1U}, std::pair{"Whole document", 2U}}) {
            caretIn(window, 0);
            QVERIFY(inDialog<ColumnsDialog>(window, "columns", [choice = scope](ColumnsDialog& dialog) {
                fill(dialog, "Number of columns", "2");
                choose(dialog, "Apply to", choice);
                dialog.accept();
            }));
            QCOMPARE(sectionOf(window, 0).columnCount.value_or(1), 2U);
            QCOMPARE(sectionOf(window, 1).columnCount.value_or(1), inSecond);
            press(window, "undo");
        }
    }

    void theDialogSaysWhyColumnsDoNotFit() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        const Document before = documentOf(window);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            fill(dialog, "Number of columns", "20");
            dialog.accept();
            QVERIFY(dialog.isVisible());
            QVERIFY(says(dialog, "do not fit between the margins"));
            fill(dialog, "Number of columns", "99");
            dialog.accept();
            QVERIFY(dialog.isVisible());
        }));
        QVERIFY(documentOf(window) == before);
    }

    void cellsAreMergedAndSplitInOneStepEach() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 1);
        press(window, "selectRows");
        const Document before = documentOf(window);
        press(window, "mergeCells");
        QCOMPARE(tableOf(window).rows[0]->cells.size(), std::size_t{1});
        QVERIFY(window.session().editor().undoLabel() == UndoLabel::MergeCells);
        const Document merged = documentOf(window);

        QVERIFY(inDialog<SplitCellDialog>(window, "splitCell", [](SplitCellDialog& dialog) {
            QCOMPARE(field<QSpinBox>(dialog, "Columns").value(), 2);
            QCOMPARE(field<QSpinBox>(dialog, "Rows").value(), 1);
            field<QSpinBox>(dialog, "Columns").setValue(3);
            dialog.accept();
        }));
        QCOMPARE(tableOf(window).rows[0]->cells.size(), std::size_t{3});
        QVERIFY(window.session().editor().undoLabel() == UndoLabel::SplitCell);
        press(window, "undo");
        QVERIFY(documentOf(window) == merged);
        press(window, "undo");
        QVERIFY(documentOf(window) == before);
    }

    void theSplitDialogSaysWhyItCannot() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 1);
        const Document before = documentOf(window);
        QVERIFY(inDialog<SplitCellDialog>(window, "splitCell", [](SplitCellDialog& dialog) {
            field<QSpinBox>(dialog, "Columns").setValue(1000);
            dialog.accept();
            QVERIFY(dialog.isVisible());
            QVERIFY(says(dialog, "too narrow") || says(dialog, "at most"));
        }));
        QVERIFY(documentOf(window) == before);
    }

    void mergeAndSplitSayWhyTheyCannotBeUsed() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 1);
        QVERIFY(!actionOf(window, "mergeCells")->isEnabled());
        QVERIFY(actionOf(window, "mergeCells")->toolTip().contains("several cells"));
        QVERIFY(actionOf(window, "mergeCells")->statusTip().contains("several cells"));
        QVERIFY(actionOf(window, "splitCell")->isEnabled());
        press(window, "selectRows");
        QVERIFY(actionOf(window, "mergeCells")->isEnabled());
        QVERIFY(!actionOf(window, "mergeCells")->toolTip().contains("several cells"));
        QVERIFY(actionOf(window, "mergeCells")->statusTip().isEmpty());
        QVERIFY(!actionOf(window, "splitCell")->isEnabled());
        QVERIFY(actionOf(window, "splitCell")->toolTip().contains("one cell"));
        const QList<QAction*> menus = window.menuBar()->actions();
        const auto table = std::ranges::find(menus, QString("&Table"), &QAction::text);
        QVERIFY(table != menus.end() && (*table)->menu()->toolTipsVisible());
    }

    void theContextMenuOpensByKeyboardAtTheCaret() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 1);
        QVERIFY(inContextMenu(window, QContextMenuEvent::Keyboard, {0, 0}, [&window](QMenu& menu) {
            QVERIFY(menu.actions().contains(actionOf(window, "copy")));
            QVERIFY(menu.actions().contains(actionOf(window, "mergeCells")));
            QVERIFY(menu.actions().contains(actionOf(window, "splitCell")));
            QVERIFY(!menu.accessibleName().isEmpty());
            // A disabled entry says why.
            const QPoint at = menu.actionGeometry(actionOf(window, "mergeCells")).center();
            QHelpEvent help(QEvent::ToolTip, at, menu.mapToGlobal(at));
            QCoreApplication::sendEvent(&menu, &help);
            QVERIFY2(QToolTip::text().contains("several cells"), qPrintable(QToolTip::text()));
            QToolTip::hideText();
        }));
        caretIn(window, 0); // outside a table there is nothing about cells
        QVERIFY(inContextMenu(window, QContextMenuEvent::Keyboard, {0, 0}, [&window](QMenu& menu) {
            QVERIFY(menu.actions().contains(actionOf(window, "paste")));
            QVERIFY(!menu.actions().contains(actionOf(window, "mergeCells")));
        }));
    }

    void theContextMenuOfAClickGoesThereButKeepsWhatItHits() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 2);
        const QPoint second = caretPlace(window);
        caretIn(window, 1);
        const auto right = [&window](QPoint at) { // what a right click asks for
            QVERIFY(inContextMenu(window, QContextMenuEvent::Mouse, at, [](QMenu& /*menu*/) {}));
        };
        right(second);
        QCOMPARE(head(window).block, paragraph(window, 2)->id);
        press(window, "selectRows");
        const Selection selected = window.session().editor().selection();
        right(second);
        QVERIFY(window.session().editor().selection() == selected);
    }

    // SPEC 6.4: the status bar says so.
    void whatIsNotTrackedSaysSo() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        const auto notice = [&window] { return window.statusBar()->currentMessage(); };
        const auto columns = [&window](const char* count) {
            return inDialog<ColumnsDialog>(window, "columns", [count](ColumnsDialog& dialog) {
                fill(dialog, "Number of columns", count);
                dialog.accept();
            });
        };
        caretIn(window, 0);
        QVERIFY(columns("2"));
        QVERIFY(notice().isEmpty()); // nothing is tracked
        window.session().editor().setTracking(true);
        QVERIFY(columns("3"));
        QVERIFY(notice().contains("not tracked"));
        caretIn(window, 0);
        press(window, "sectionBreak"); // which is
        QVERIFY(!notice().contains("not tracked"));
        caretIn(window, 2); // the first cell, now that the break made a paragraph
        press(window, "selectRows");
        press(window, "mergeCells");
        QVERIFY(notice().contains("not tracked"));
        QVERIFY(
            inDialog<SplitCellDialog>(window, "splitCell", [](SplitCellDialog& dialog) { dialog.accept(); }));
        QVERIFY(notice().contains("not tracked"));
    }
};

QTEST_MAIN(LayoutCommandsTest)
#include "layout_commands_test.moc"
