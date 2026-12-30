#include "app/columns_dialog.h"
#include "app/find_bar.h"
#include "app/image_dialog.h"
#include "app/number_text.h"
#include "app/table_dialog.h"
#include "core/commands/images.h"
#include "core/commands/notes.h"
#include "core/commands/sections.h"
#include "core/edit/block_path.h"
#include "support/pictures.h"
#include "ui/controls.h"

#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QHelpEvent>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QToolTip>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <optional>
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

// Two columns of 100 and 200 points, with the caret in the first paragraph.
void giveOwnWidths(MainWindow& window) {
    caretIn(window, 0);
    QVERIFY(window.canvas().run([](const EditContext& context) {
        return setColumns(context,
                          {.count = 2, .unequal = {{fromPoints(100), fromPoints(20)}, {fromPoints(200), 0}}},
                          SectionScope::Selected);
    }));
}

// Opens the editor of a cell as a person does, and types into it.
void typeInCell(QTableWidget& widths, int row, const QString& text) {
    widths.setFocus();
    widths.setCurrentCell(row, 0);
    widths.editItem(widths.item(row, 0));
    auto* editor = qobject_cast<QLineEdit*>(QApplication::focusWidget());
    QVERIFY(editor && widths.isAncestorOf(editor));
    editor->selectAll();
    QTest::keyClick(editor, Qt::Key_Delete);
    QTest::keyClicks(editor, text);
}

bool isInNote(MainWindow& window) {
    const std::optional<BlockPath> path = findNode(documentOf(window), head(window).block);
    return path && path->story->kind == StoryKind::Footnote;
}

bool hasFocusIn(const QWidget& widget) {
    const QWidget* focus = QApplication::focusWidget();
    return focus && (focus == &widget || widget.isAncestorOf(focus));
}

// A picture in the line, and two beside the text that are behind and in front of where it would be.
Document withPictures() {
    const auto floating = [](std::uint32_t order) {
        Image image = imageOf(quarters(20, 20));
        image.layout = FloatLayout{};
        image.layout->stackOrder = order;
        return image;
    };
    return withBody(
        defaultDocument(PageSize::A4),
        Numberer(1).list(blocks(p({obj(imageOf(quarters(60, 40)))}), p({r(u"one "), obj(floating(1))}),
                                p({r(u"three "), obj(floating(3))}))));
}

void selectPicture(MainWindow& window) {
    const BlockId id = paragraph(window, 0)->id;
    QVERIFY(window.canvas().run([id](const EditContext&) {
        Transaction result;
        result.selectionAfter = Selection{{id, 0}, {id, 1}};
        return result;
    }));
}

ImageLayout layoutOfFirst(MainWindow& window) {
    return std::get<Ref<Image>>(paragraph(window, 0)->objects.at(0))->layout;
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

    // With buttons that take no focus by a click, as on macOS, the editor is still open.
    void aWrongWidthInAnOpenCellIsNotTaken() {
        for (const char* wrong : {"abc", "", "999999999"}) {
            MainWindow window(withTable(), fakeTools());
            QVERIFY(isReady(window));
            giveOwnWidths(window);
            const Document before = documentOf(window);
            QVERIFY(inDialog<ColumnsDialog>(window, "columns", [wrong](ColumnsDialog& dialog) {
                typeInCell(field<QTableWidget>(dialog, "Widths of the columns"), 0, wrong);
                QPushButton* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
                ok->setFocusPolicy(Qt::TabFocus);
                QTest::mouseClick(ok, Qt::LeftButton);
                QVERIFY(dialog.isVisible());
            }));
            QVERIFY2(documentOf(window) == before, wrong);
        }
    }

    void tabLeavesTheTableOfWidths() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        giveOwnWidths(window);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            auto& widths = field<QTableWidget>(dialog, "Widths of the columns");
            typeInCell(widths, 0, "5");
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
            QVERIFY(!hasFocusIn(widths));
            QCOMPARE(widths.item(0, 0)->text(), QString("5"));
            // Only going through it opens no editor, and Tab leaves too.
            widths.setFocus();
            QTest::keyClick(&widths, Qt::Key_Down);
            QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(&widths));
            QTest::keyClick(&widths, Qt::Key_Backtab, Qt::ShiftModifier);
            QVERIFY(!hasFocusIn(widths));
        }));
    }

    void equalAndBackIsAChangeOfOwnWidths() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        giveOwnWidths(window);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            click(dialog, "Equal width");
            click(dialog, "Equal width");
            dialog.accept();
        }));
        const std::vector<Column> own = sectionOf(window, 0).unequalColumns.value_or(std::vector<Column>());
        QCOMPARE(own.size(), std::size_t{2});
        QCOMPARE(own.front().width, own.back().width); // as the table showed
    }

    void aRefusalOfOwnWidthsLeavesThemToBeCorrected() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        giveOwnWidths(window);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            auto& widths = field<QTableWidget>(dialog, "Widths of the columns");
            widths.item(0, 0)->setText(numberText(1000));
            dialog.accept();
            QVERIFY(dialog.isVisible());
            QVERIFY(hasFocusIn(widths));
            // A new number counts once its field is left, not at each letter.
            fill(dialog, "Number of columns", "3");
            QCOMPARE(widths.rowCount(), 2);
            widths.setFocus();
            QCOMPARE(widths.rowCount(), 3);
        }));
    }

    void aFileWithVeryManyColumnsFillsNoMoreThanTheMost() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        QVERIFY(window.canvas().run([](const EditContext& context) {
            return applySectionProps(
                context,
                [](const SectionProps& section) {
                    SectionProps result = section;
                    result.unequalColumns = std::vector<Column>(200'000, Column{fromPoints(40), 0});
                    return result;
                },
                SectionScope::Selected);
        }));
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            QCOMPARE(field<QTableWidget>(dialog, "Widths of the columns").rowCount(),
                     static_cast<int>(mostSectionColumns));
        }));
    }

    void untouchedFieldsStayAsTheyAreInEachSection() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        press(window, "sectionBreak");
        for (const std::size_t section : {std::size_t{0}, std::size_t{1}})
            QVERIFY(window.canvas().run([section](const EditContext& context) {
                return setColumns(context, {.count = static_cast<std::uint32_t>(section) + 2},
                                  SectionScope::Selected, section);
            }));
        caretIn(window, 0);
        const Document before = documentOf(window);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            click(dialog, "Line between");
            choose(dialog, "Apply to", "Whole document");
            dialog.accept();
        }));
        for (const std::size_t section : {std::size_t{0}, std::size_t{1}}) {
            QCOMPARE(sectionOf(window, section).columnCount.value_or(1),
                     static_cast<std::uint32_t>(section) + 2);
            QVERIFY(sectionOf(window, section).columnSeparator.value_or(false));
        }
        press(window, "undo");
        QVERIFY(documentOf(window) == before); // one step for both
    }

    // A file may have a column narrower than the dialog would make one.
    void theLineBetweenNeedsNoColumnToBeWideEnough() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        press(window, "sectionBreak");
        const std::vector<Column> narrow{{fromPoints(20), 0}, {fromPoints(200), 0}};
        QVERIFY(window.canvas().run([&narrow](const EditContext& context) {
            return applySectionProps(
                context,
                [&narrow](const SectionProps& section) {
                    SectionProps result = section;
                    result.columnCount = 2;
                    result.unequalColumns = narrow;
                    return result;
                },
                SectionScope::Selected, std::size_t{0});
        }));
        QVERIFY(window.canvas().run([](const EditContext& context) {
            return setColumns(context, {.count = 3}, SectionScope::Selected, std::size_t{1});
        }));
        window.session().editor().setTracking(true);
        caretIn(window, 2);
        const Document before = documentOf(window);
        QVERIFY(inDialog<ColumnsDialog>(window, "columns", [](ColumnsDialog& dialog) {
            click(dialog, "Line between");
            choose(dialog, "Apply to", "Whole document");
            dialog.accept();
        }));
        for (const std::size_t section : {std::size_t{0}, std::size_t{1}}) {
            QVERIFY(sectionOf(window, section).columnSeparator.value_or(false));
            QVERIFY(!sectionOf(window, section).propsChange); // columns are not tracked
        }
        QVERIFY(sectionOf(window, 0).unequalColumns == narrow);
        QVERIFY(window.statusBar()->currentMessage().contains("not tracked"));
        press(window, "undo");
        QVERIFY(documentOf(window) == before);
    }

    void aRightClickBesideASelectedLineKeepsTheSelection() {
        MainWindow window(
            withBody(defaultDocument(PageSize::A4), Numberer(1).list(blocks(p(u"a first line that is long"),
                                                                            p(u""), p(u"ab"), p(u"after")))),
            fakeTools());
        QVERIFY(isReady(window));
        std::vector<QPoint> beside;
        for (const std::size_t index : {std::size_t{1}, std::size_t{2}}) {
            const BlockId id = paragraph(window, index)->id;
            const auto end = static_cast<std::uint32_t>(paragraph(window, index)->text.size());
            select(window, {id, end}, {id, end});
            QVERIFY(window.canvas().run([](const EditContext&) { return Transaction{}; }));
            beside.push_back(caretPlace(window) + QPoint(60, 0));
        }
        const Selection all{{paragraph(window, 0)->id, 0}, {paragraph(window, 2)->id, 2}};
        select(window, all.anchor, all.head);
        for (const QPoint at : beside) {
            QVERIFY(inContextMenu(window, QContextMenuEvent::Mouse, at, [](QMenu& /*menu*/) {}));
            QVERIFY(window.session().editor().selection() == all);
        }
    }

    void aRightClickOutsideTheEditedHeaderOpensNothing() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        const QPoint body = caretPlace(window);
        press(window, "editHeader");
        type(window, "abc");
        press(window, "selectAll");
        const Selection selected = window.session().editor().selection();
        QVERIFY(!inContextMenu(window, QContextMenuEvent::Mouse, body, [](QMenu& /*menu*/) {}));
        QVERIFY(window.session().editor().selection() == selected);
    }

    void theMenuKeyOpensInsideTheCanvas() {
        MainWindow window(manyPages(100), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().verticalScrollBar()->setValue(window.canvas().verticalScrollBar()->maximum());
        QVERIFY(window.canvas().inputMethodQuery(Qt::ImCursorRectangle).toRect().bottom() < 0);
        QVERIFY(inContextMenu(window, QContextMenuEvent::Keyboard, {0, 0}, [&window](QMenu& menu) {
            const int top = window.canvas().viewport()->mapToGlobal(QPoint(0, 0)).y();
            QVERIFY2(menu.pos().y() >= top, qPrintable(QString::number(menu.pos().y())));
        }));
    }

    // Ctrl with Alt is AltGr on Windows: what it types there is typed, and no key of ours.
    void noKeyWithCtrlAndAltTakesAwayACharacter() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        for (const ActionRegistry::Entry& entry : window.registry().entries())
            for (const QKeySequence& keys : entry.action->shortcuts())
                if (keys[0].keyboardModifiers().testFlags(Qt::ControlModifier | Qt::AltModifier))
                    QCOMPARE(entry.id, QString("insertFootnote"));
        caretIn(window, 0);
        QTest::sendKeyEvent(QTest::Click, &window.canvas(), Qt::Key_F, QString("["),
                            Qt::ControlModifier | Qt::AltModifier);
        const QString text = QString::fromStdU16String(paragraph(window, 0)->text);
#ifdef Q_OS_MACOS // where these are Command and Option, which type nothing
        QVERIFY(isInNote(window));
        QVERIFY(!text.contains('['));
#else
        QVERIFY(!isInNote(window));
        QVERIFY(text.contains('['));
#endif
    }

    void aFootnoteIsInsertedAndTheSameKeyOrEscapeGoesBack() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        const Document before = documentOf(window);
        const BlockId body = head(window).block;

        press(window, "insertFootnote");
        QVERIFY(isInNote(window));
        QVERIFY(showsCaret(window));
        const Position inNote = head(window);
        press(window, "insertFootnote"); // back, behind the reference
        QCOMPARE(head(window), (Position{body, 2}));
        QVERIFY(showsCaret(window));
        press(window, "undo");
        QVERIFY(documentOf(window) == before); // one step

        press(window, "redo");
        select(window, inNote, inNote);
        press(window, Qt::Key_Escape);
        QCOMPARE(head(window), (Position{body, 2}));
    }

    void aFootnoteIsDeletedFromItsNoteOrBesideItsReference() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        const Document before = documentOf(window);
        QVERIFY(!actionOf(window, "deleteFootnote")->isEnabled());
        QVERIFY(actionOf(window, "deleteFootnote")->toolTip().contains("no footnote"));
        press(window, "insertFootnote");
        const Document with = documentOf(window);

        QVERIFY(actionOf(window, "deleteFootnote")->isEnabled()); // in the note
        QVERIFY(inContextMenu(window, QContextMenuEvent::Keyboard, {0, 0}, [&window](QMenu& menu) {
            QVERIFY(menu.actions().contains(actionOf(window, "deleteFootnote")));
        }));
        press(window, "deleteFootnote");
        QVERIFY(documentOf(window) == before);
        QVERIFY(window.session().editor().undoLabel() == UndoLabel::DeleteFootnote);
        press(window, "undo");
        QVERIFY(documentOf(window) == with);

        press(window, Qt::Key_Escape); // beside the reference
        QVERIFY(!isInNote(window));
        press(window, "deleteFootnote");
        QVERIFY(documentOf(window) == before);
    }

    void theMenuWrapsAPictureAndPutsItBack() {
        MainWindow window(withPictures(), fakeTools());
        QVERIFY(isReady(window));
        selectPicture(window);
        const Document before = documentOf(window);
        QVERIFY(choiceOf(window, "wrapText", "In Line with Text")->isChecked());
        for (const auto& [name, mode] :
             {std::pair{"Square", WrapMode::Square}, std::pair{"Top and Bottom", WrapMode::TopAndBottom},
              std::pair{"Behind Text", WrapMode::Behind}, std::pair{"In Front of Text", WrapMode::InFront}}) {
            choiceOf(window, "wrapText", name)->trigger();
            const ImageLayout wrapped = layoutOfFirst(window);
            QVERIFY2(wrapped && wrapped->wrap == mode, name);
            QVERIFY2(choiceOf(window, "wrapText", name)->isChecked(), name);
            press(window, "undo");
            QVERIFY2(documentOf(window) == before, name);
        }
        choiceOf(window, "wrapText", "Square")->trigger();
        choiceOf(window, "wrapText", "In Line with Text")->trigger();
        QVERIFY(!layoutOfFirst(window));
    }

    void thePictureIsOrderedAmongTheOthers() {
        MainWindow window(withPictures(), fakeTools());
        QVERIFY(isReady(window));
        selectPicture(window);
        QVERIFY(!actionOf(window, "order")->isEnabled()); // in the line
        QVERIFY(actionOf(window, "order")->toolTip().contains("in the line"));
        QVERIFY(window.canvas().run([](const EditContext& context) {
            FloatLayout layout;
            layout.stackOrder = 2;
            return setImageLayout(context, layout);
        }));
        const Document before = documentOf(window);
        QVERIFY(actionOf(window, "order")->isEnabled());
        for (const char* name : {"Send to Back", "Send Backward", "Bring Forward", "Bring to Front"}) {
            choiceOf(window, "order", name)->trigger();
            QVERIFY2(!(documentOf(window) == before), name);
            press(window, "undo");
            QVERIFY2(documentOf(window) == before, name);
        }
        QVERIFY(inContextMenu(window, QContextMenuEvent::Keyboard, {0, 0}, [&window](QMenu& menu) {
            QVERIFY(menu.actions().contains(actionOf(window, "wrapText")));
            QVERIFY(menu.actions().contains(actionOf(window, "order")));
        }));
    }

    void thePictureDialogHasWrappingAndPosition() {
        MainWindow window(withPictures(), fakeTools());
        QVERIFY(isReady(window));
        selectPicture(window);
        const Document before = documentOf(window);
        const auto position = [](const char* name, const QDialog& dialog) {
            return field<QLineEdit>(const_cast<QDialog&>(dialog), name).isEnabled();
        };
        QVERIFY(inDialog<ImageDialog>(window, "image", [&position](ImageDialog& dialog) {
            QVERIFY(!position("From the left of the column", dialog)); // in the line
            choose(dialog, "Wrap text", "Square");
            QVERIFY(position("From the left of the column", dialog));
            fill(dialog, "From the left of the column", "3");
            fill(dialog, "From the top of the paragraph", "-1");
            dialog.accept();
        }));
        const ImageLayout made = layoutOfFirst(window);
        QVERIFY(made.has_value());
        if (made) { // said so, which the linter does not take from a test's macro
            QVERIFY(made->wrap == WrapMode::Square);
            QVERIFY(made->horizontal.offset > 0 && made->vertical.offset < 0);
            QVERIFY(made->horizontal.origin == FloatOrigin::Column && !made->horizontal.alignment);
        }
        const Document wrapped = documentOf(window);
        QVERIFY(inDialog<ImageDialog>(window, "image", [](ImageDialog& dialog) { dialog.accept(); }));
        QVERIFY(documentOf(window) == wrapped); // nothing touched
        press(window, "undo");
        QVERIFY(documentOf(window) == before);
    }

    void altGrTypesInTheFindBarToo() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 0);
        press(window, "find");
        auto& find = field<QLineEdit>(window.findBar(), "Find");
        find.clear();
        QTest::sendKeyEvent(QTest::Click, &find, Qt::Key_F, QString("["),
                            Qt::ControlModifier | Qt::AltModifier);
#ifdef Q_OS_MACOS // Command and Option type nothing
        QVERIFY(isInNote(window));
        QVERIFY(window.canvas().hasFocus()); // where the note is written
#else
        QVERIFY(!isInNote(window));
        QCOMPARE(find.text(), QString("["));
#endif
    }

    // A file may have one there, which no command makes.
    void aFloatingPictureInANoteTakesWhatItCan() {
        MainWindow window(withPictures(), fakeTools());
        QVERIFY(isReady(window));
        caretIn(window, 1);
        press(window, "insertFootnote");
        QVERIFY(window.canvas().run(
            [](const EditContext& context) { return insertImage(context, imageOf(quarters(20, 20))); }));
        const Position behind = head(window);
        const Position at{behind.block, behind.offset - 1};
        QVERIFY(window.canvas().run([at, behind](const EditContext&) {
            Image floating = imageOf(quarters(20, 20));
            floating.layout = FloatLayout{};
            Transaction result;
            result.steps.emplace_back(
                ReplaceObject{at.block, at.offset, std::make_shared<const Image>(std::move(floating))});
            result.selectionAfter = Selection{at, behind};
            return result;
        }));
        const auto now = [&window] {
            return selectedImage(documentOf(window), window.session().editor().selection());
        };
        QVERIFY(inDialog<ImageDialog>(window, "image", [](ImageDialog& dialog) {
            field<QPlainTextEdit>(dialog, "Alternative text").setPlainText("A flag");
            dialog.accept();
            QVERIFY2(!dialog.isVisible(), "refused");
        }));
        QVERIFY(now() && now()->image->altText == u"A flag");
        QVERIFY(actionOf(window, "wrapText")->isEnabled()); // it can be put into the line
        choiceOf(window, "wrapText", "In Line with Text")->trigger();
        QVERIFY(now() && !now()->image->layout);
    }

    // SPEC 6.4 lists these too.
    void whatElseIsNotTrackedSaysSo() {
        MainWindow window(withPictures(), fakeTools());
        QVERIFY(isReady(window));
        window.session().editor().setTracking(true);
        const auto notice = [&window] { return window.statusBar()->currentMessage(); };
        selectPicture(window);
        QVERIFY(inDialog<ImageDialog>(window, "image", [](ImageDialog& dialog) {
            field<QPlainTextEdit>(dialog, "Alternative text").setPlainText("A flag");
            dialog.accept();
        }));
        QVERIFY(notice().contains("not tracked"));
        caretIn(window, 1);
        type(window, "x"); // which is
        QVERIFY(notice().isEmpty());
        press(window, "editHeader");
        QVERIFY(notice().contains("not tracked")); // a header that was not there
    }

    // One step of a tracked change and one that is not.
    void aStepThatIsPartlyUntrackedSaysSo() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        window.session().editor().setTracking(true);
        const auto notice = [&window] { return window.statusBar()->currentMessage(); };
        caretIn(window, 1);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            choose(dialog, "Table alignment", "Center");
            fill(dialog, "Column width", "1");
            dialog.accept();
        }));
        QVERIFY(notice().contains("not tracked"));
        caretIn(window, 0);
        press(window, "editHeader");
        type(window, "x");
        QVERIFY(notice().isEmpty());
        press(window, "differentFirstPage"); // which also makes the header of the first page
        QVERIFY(notice().contains("not tracked"));
    }

    void insertFootnoteSaysWhyNotInAHeader() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        const QAction* insert = actionOf(window, "insertFootnote");
        QVERIFY(!insert->isEnabled());
        QVERIFY(insert->toolTip().contains("header or footer"));
    }
};

QTEST_MAIN(LayoutCommandsTest)
#include "layout_commands_test.moc"
