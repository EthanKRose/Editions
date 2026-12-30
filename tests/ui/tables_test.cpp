#include "app/number_text.h"
#include "app/table_dialog.h"
#include "app/table_size.h"
#include "ui/controls.h"

#include <QAccessible>
#include <QCursor>
#include <QMenu>
#include <QSpinBox>
#include <QToolButton>

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

TableProps bare() {
    TableProps props;
    props.fixedLayout = true;
    props.marginTop = props.marginBottom = props.marginStart = props.marginEnd = 0;
    return props;
}
TableProps ruled() {
    TableProps props = bare();
    props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = props.borderInsideH =
        props.borderInsideV = Border{BorderStyle::Single, 8, 0, {}};
    return props;
}

// Three rows of three cells with the letters from a to i, 30 points wide each, between two paragraphs, at
// (10, 20) of a page of 120 by 70 points. The paragraphs have the indexes 0 to 10.
Document withTable(TableProps props = ruled()) {
    std::vector<Row> rows;
    for (const char16_t first : {u'a', u'd', u'g'}) {
        const auto letter = [first](int more) {
            return cell(p(std::u16string(1, static_cast<char16_t>(first + more))));
        };
        rows.push_back(row(letter(0), letter(1), letter(2)));
    }
    Table made = table(rows[0], rows[1], rows[2]);
    made.props = ref(std::move(props));
    made.grid.assign(3, pt(30));
    return withBody(pages(p()), Numberer(1).list(blocks(p(u"before"), made, p(u"after"))));
}
TableProps rightToLeft() {
    TableProps props = ruled();
    props.rightToLeft = true;
    return props;
}

// Twelve rows on several pages, which repeat the first one, with a page of text before and behind. The first
// column can be merged over the rows 4 to 7.
Document longTable(bool isMerged = false) {
    Table made;
    for (std::size_t i = 0; i < 12; ++i) {
        Row each = row(cell(p(u"a")), cell(p(u"b")), cell(p(u"c")));
        if (i == 0)
            each.props = ref(only(&RowProps::repeatAsHeader, true));
        if (isMerged && i >= 4 && i <= 7) {
            Cell first = *each.cells[0];
            first.props =
                ref(only(&CellProps::verticalMerge, i == 4 ? VerticalMerge::Start : VerticalMerge::Continue));
            each.cells[0] = ref(std::move(first));
        }
        made.rows.push_back(ref(std::move(each)));
    }
    made.props = ref(ruled());
    made.grid.assign(3, pt(30));
    std::vector<Block> all(7, block(p(u"before")));
    all.push_back(ref(std::move(made)));
    all.insert(all.end(), 12, block(p(u"after")));
    return withBody(pages(p()), Numberer(1).list(BlockList(all)));
}

// Rows of 10 points in two columns of 100 points, 12 points apart and five rows high. The first two cells of
// the last row can be merged.
Document tableInColumns(std::size_t rows, bool isMerged = false) {
    Table made;
    for (std::size_t i = 0; i < rows; ++i) {
        Row each = row(cell(p(u"a")), cell(p(u"b")), cell(p(u"c")));
        if (isMerged && i + 1 == rows) {
            each = row(cell(p(u"a")), cell(p(u"c")));
            Cell wide = *each.cells[0];
            wide.props = ref(only(&CellProps::gridSpan, 2U));
            each.cells[0] = ref(std::move(wide));
        }
        RowProps props;
        props.height = pt(10);
        props.heightRule = HeightRule::Exactly;
        each.props = ref(std::move(props));
        made.rows.push_back(ref(std::move(each)));
    }
    made.props = ref(ruled());
    made.grid.assign(3, pt(30));
    Document document = withBody(pages(p()), Numberer(1).list(blocks(std::move(made), p(u"after"))));
    SectionProps section = *document.finalSection;
    section.pageWidth = pt(232);
    section.pageHeight = pt(75);
    section.marginLeft = section.marginRight = section.marginTop = section.marginBottom = pt(10);
    section.columnCount = 2;
    section.columnSpacing = pt(12);
    document.finalSection = ref(std::move(section));
    return document;
}

const Table& tableIn(MainWindow& window) {
    const auto& all = body(window.session().editor().document());
    const auto found =
        std::ranges::find_if(all, [](const Block& each) { return std::holds_alternative<Ref<Table>>(each); });
    if (found == all.end())
        qFatal("no table");
    return *std::get<Ref<Table>>(*found);
}
std::size_t rowsIn(MainWindow& window) { return tableIn(window).rows.size(); }
std::size_t columnsIn(MainWindow& window) { return tableIn(window).grid.size(); }

// In points, rounded to half ones: a pixel is less at every zoom that is tried.
std::vector<double> widthsIn(MainWindow& window) {
    std::vector<double> result;
    for (const Emu width : tableIn(window).grid)
        result.push_back(std::round(toPoints(width) * 2) / 2);
    return result;
}

void put(MainWindow& window, std::size_t index, std::uint32_t offset = 0) {
    const BlockId id = paragraph(window, index)->id;
    select(window, {id, offset}, {id, offset});
}
Selection allOf(MainWindow& window, std::size_t from, std::size_t to) {
    const Ref<Paragraph> first = paragraph(window, from), last = paragraph(window, to);
    return {{first->id, 0}, {last->id, static_cast<std::uint32_t>(last->text.size())}};
}

// 0 if it is text.
std::size_t cellsSelected(MainWindow& window) {
    const auto cells = selectedCells(window.session().editor().document(), selection(window));
    return cells ? cells->cells.size() : 0;
}

const CellBox& boxOf(MainWindow& window, std::uint32_t row, std::uint32_t column) {
    const auto& cells = window.session().layout().state().pages[0]->cells;
    const auto found = std::ranges::find_if(
        cells, [&](const CellBox& box) { return box.row == row && box.column == column; });
    if (found == cells.end())
        qFatal("no such cell");
    return *found;
}
QRectF areaOf(MainWindow& window, std::uint32_t row, std::uint32_t column) {
    const Rect& rect = boxOf(window, row, column).rect;
    const double scale = window.canvas().zoom() * 96 / 72;
    return {window.canvas().pageRect(0).topLeft() + QPointF(toPoints(rect.x), toPoints(rect.y)) * scale,
            QSizeF(toPoints(rect.width), toPoints(rect.height)) * scale};
}
void clickAt(MainWindow& window, QPointF place, Qt::KeyboardModifiers held = {}) {
    QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, held, place.toPoint());
}
void moveTo(MainWindow& window, QPointF place) { // with the button down
    QWidget& view = *window.canvas().viewport();
    QMouseEvent move(QEvent::MouseMove, place, view.mapToGlobal(place), Qt::NoButton, Qt::LeftButton, {});
    QCoreApplication::sendEvent(&view, &move);
}
// Moves with the button down, but does not let it go.
void pull(MainWindow& window, QPointF from, QPointF by) {
    send(window, QEvent::MouseButtonPress, from, 1000);
    for (const double part : {0.5, 1.0})
        moveTo(window, from + by * part);
}
// The place of a row of longTable(), on the first page that shows it.
std::pair<std::size_t, const CellBox*> placeOfRow(MainWindow& window, std::uint32_t row) {
    const auto& all = window.session().layout().state().pages;
    for (std::size_t page = 0; page < all.size(); ++page)
        for (const CellBox& box : all[page]->cells)
            if (box.row == row && box.column == 1 && !box.isRepeated)
                return {page, &box};
    qFatal("no such row");
    return {};
}
std::size_t pageOfRow(MainWindow& window, std::uint32_t row) { return placeOfRow(window, row).first; }
QRectF areaOfRow(MainWindow& window, std::uint32_t row) { // its three cells
    const auto [page, box] = placeOfRow(window, row);
    const double scale = window.canvas().zoom() * 96 / 72;
    return {window.canvas().pageRect(page).topLeft() +
                QPointF(toPoints(box->rect.x) - 30, toPoints(box->rect.y)) * scale,
            QSizeF(90, toPoints(box->rect.height)) * scale};
}
QPointF besideRow(MainWindow& window, std::uint32_t row) {
    const QRectF area = areaOfRow(window, row);
    return {area.left() - 9, area.center().y()};
}
std::pair<std::size_t, std::size_t> rowsSelected(MainWindow& window) {
    const auto cells = selectedCells(window.session().editor().document(), selection(window));
    return cells ? std::pair{cells->area.firstRow, cells->area.endRow}
                 : std::pair<std::size_t, std::size_t>{};
}
void letGo(MainWindow& window, QPointF place) { send(window, QEvent::MouseButtonRelease, place, 1100); }
// The border behind a cell of the first row, by this many points.
void dragBorder(MainWindow& window, std::uint32_t column, double points, bool isRightToLeft = false) {
    const QRectF cell = areaOf(window, 0, column);
    const QPointF from(isRightToLeft ? cell.left() : cell.right(), cell.center().y());
    const QPointF by(points * window.canvas().zoom() * 96 / 72, 3);
    pull(window, from, by);
    letGo(window, from + by);
}

} // namespace

class TablesTest : public WindowTest {
    Q_OBJECT

private slots:
    // ---- Inserting ----

    void theDialogInsertsATable() {
        MainWindow window(text({u"one", u"two"}));
        QVERIFY(isReady(window));
        click(window, at(2, 0));
        QVERIFY(inDialog<InsertTableDialog>(window, "insertTable", [](InsertTableDialog& dialog) {
            field<QSpinBox>(dialog, "Columns").setValue(4);
            field<QSpinBox>(dialog, "Rows").setValue(2);
            dialog.accept();
        }));
        QCOMPARE(rowsIn(window), std::size_t{2});
        QCOMPARE(columnsIn(window), std::size_t{4});
        QCOMPARE(head(window).block, paragraph(window, 1)->id); // in the first cell
        type(window, "x");
        QCOMPARE(textOf(window), QString("one|x||||||||two"));
        press(window, "undo");
        press(window, "undo"); // one step
        QCOMPARE(textOf(window), QString("one|two"));
    }

    void theDialogKeepsToTheLimits() {
        MainWindow window(text({u"one"}));
        QVERIFY(isReady(window));
        QVERIFY(inDialog<InsertTableDialog>(window, "insertTable", [](InsertTableDialog& dialog) {
            auto &columns = field<QSpinBox>(dialog, "Columns"), &rows = field<QSpinBox>(dialog, "Rows");
            rows.setValue(1'000'000);
            QCOMPARE(rows.value(), 33'333);
            columns.setValue(5'000);
            QCOMPARE(columns.value(), 1'024);
            QCOMPARE(rows.value(), 97);
            dialog.reject();
        }));
        QVERIFY(!window.session().editor().undoLabel());
    }

    void theSquaresInsertATableByKeyboard() {
        MainWindow window(text({u"one"}));
        QVERIFY(isReady(window));
        auto& button = field<QToolButton>(window.toolbar(), "Insert table");
        button.setFocus();
        bool wasThere = false;
        QTimer waiting; // the menu has an event loop of its own
        connect(&waiting, &QTimer::timeout, &window, [&] {
            QWidget* menu = QApplication::activePopupWidget();
            if (!menu)
                return;
            waiting.stop();
            auto& grid = field<TableSizeGrid>(*menu, "Table size");
            wasThere = grid.hasFocus() || menu->focusWidget() == &grid;
            for (const Qt::Key key : {Qt::Key_Right, Qt::Key_Right, Qt::Key_Down, Qt::Key_Left, Qt::Key_Down})
                QTest::keyClick(menu->windowHandle(), key);
            QCOMPARE(grid.accessibleDescription(), QString("2 columns, 3 rows"));
            QTest::keyClick(menu->windowHandle(), Qt::Key_Return);
            if (QWidget* open = QApplication::activePopupWidget()) {
                open->close();
                QFAIL("the menu stays open");
            }
        });
        waiting.start(1);
        QTest::keyClick(&button, Qt::Key_Space);
        QTRY_VERIFY(wasThere);
        QCOMPARE(rowsIn(window), std::size_t{3});
        QCOMPARE(columnsIn(window), std::size_t{2});
        window.activateWindow(); // the offscreen platform does not after a menu
        QTRY_VERIFY(window.canvas().hasFocus());
    }

    void theSquaresInsertATableByMouse() {
        TableSizeGrid grid;
        grid.resize(grid.sizeHint());
        grid.show();
        QVERIFY(QTest::qWaitForWindowExposed(&grid));
        std::pair<std::size_t, std::size_t> size;
        connect(&grid, &TableSizeGrid::chosen, this,
                [&size](std::size_t rows, std::size_t columns) { size = {rows, columns}; });
        QTest::mouseClick(&grid, Qt::LeftButton, {}, QPoint(8 + 3 * 20 + 10, 8 + 20 + 10));
        QCOMPARE(size, std::pair(std::size_t{2}, std::size_t{4}));
        QTest::mouseMove(&grid, QPoint(5'000, 5'000)); // no farther than there are squares
        QTest::mouseClick(&grid, Qt::LeftButton, {}, QPoint(grid.width() - 1, grid.height() - 1));
        QCOMPARE(size, std::pair(std::size_t{8}, std::size_t{10}));
    }

    // ---- Rows and columns ----

    void rowsAndColumnsComeAndGoByKeys() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        put(window, 5); // e
        for (const auto& [id, rows, columns] :
             {std::tuple{"insertRowsAbove", 4U, 3U}, std::tuple{"insertRowsBelow", 4U, 3U},
              std::tuple{"insertColumnsLeft", 3U, 4U}, std::tuple{"insertColumnsRight", 3U, 4U},
              std::tuple{"deleteRows", 2U, 3U}, std::tuple{"deleteColumns", 3U, 2U}}) {
            press(window, id);
            QCOMPARE(rowsIn(window), std::size_t{rows});
            QCOMPARE(columnsIn(window), std::size_t{columns});
            press(window, "undo");
            QCOMPARE(textOf(window), QString("before|a|b|c|d|e|f|g|h|i|after"));
        }
    }

    void withoutATableItsCommandsCannotBeUsed() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        const char* const ids[] = {"insertRowsAbove",    "insertRowsBelow", "insertColumnsLeft",
                                   "insertColumnsRight", "deleteRows",      "deleteColumns",
                                   "selectRows",         "selectColumns",   "selectTable",
                                   "tableProperties"};
        put(window, 0);
        for (const char* id : ids)
            QVERIFY2(!actionOf(window, id)->isEnabled(), id);
        put(window, 1);
        for (const char* id : ids)
            QVERIFY2(actionOf(window, id)->isEnabled(), id);
        QVERIFY(actionOf(window, "insertTable")->isEnabled());
    }

    // ---- Tab ----

    void tabInTheLastCellAddsARow() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        put(window, 9, 1);
        press(window, Qt::Key_Tab);
        QCOMPARE(rowsIn(window), std::size_t{4});
        QCOMPARE(head(window).block, paragraph(window, 10)->id); // the first new cell
        type(window, "x");
        QCOMPARE(textOf(window), QString("before|a|b|c|d|e|f|g|h|i|x|||after"));
        press(window, "undo");
        press(window, "undo"); // one step
        QCOMPARE(textOf(window), QString("before|a|b|c|d|e|f|g|h|i|after"));
        select(window, allOf(window, 1, 9).anchor, allOf(window, 1, 9).head); // from the last cell on
        press(window, Qt::Key_Tab);
        QCOMPARE(rowsIn(window), std::size_t{4}); // not as many as were selected
    }

    void anotherKeyTypesATabInACell() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        put(window, 1, 1);
#ifdef Q_OS_MACOS
        press(window, Qt::Key_Tab, Qt::AltModifier);
#else
        press(window, Qt::Key_Tab, Qt::ControlModifier);
#endif
        QCOMPARE(paragraph(window, 1)->text, std::u16string(u"a\t"));
        QCOMPARE(head(window), (Position{paragraph(window, 1)->id, 2}));
    }

    // ---- Selecting ----

    void rowsAndColumnsAreSelectedByKeys() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        put(window, 5); // e
        press(window, "selectRows");
        QCOMPARE(selection(window), allOf(window, 4, 6));
        press(window, "selectTable");
        QCOMPARE(selection(window), allOf(window, 1, 9));
        put(window, 5);
        press(window, "selectColumns");
        QCOMPARE(selection(window), allOf(window, 2, 8));
        press(window, "deleteColumns");
        QCOMPARE(textOf(window), QString("before|a|c|d|f|g|i|after"));
    }

    void aClickBesideTheTableSelectsARowOrAColumn() {
        for (const double zoom : {1.0, 1.7, 3.0}) {
            MainWindow window(withTable(), fakeTools());
            QVERIFY(isReady(window));
            window.canvas().setZoom(zoom);
            const QRectF cell = areaOf(window, 1, 0);
            clickAt(window, {cell.left() - 9, cell.center().y()});
            QCOMPARE(selection(window), allOf(window, 4, 6));
            const QRectF top = areaOf(window, 0, 2);
            clickAt(window, {top.center().x(), top.top() - 3});
            QCOMPARE(selection(window), allOf(window, 3, 9));
            QCOMPARE(cellsSelected(window), std::size_t{3});
            clickAt(window, cell.center()); // in it as ever
            QCOMPARE(selection(window).anchor, selection(window).head);
        }
    }

    void aClickBesideARowInTheSecondColumnSelectsThatRow() {
        MainWindow window(tableInColumns(10), fakeTools());
        QVERIFY(isReady(window));
        QCOMPARE(boxOf(window, 4, 0).inColumn, std::uint32_t{0});
        QCOMPARE(boxOf(window, 5, 0).inColumn, std::uint32_t{1});
        using Rows = std::pair<std::size_t, std::size_t>;
        const auto beside = [&window](std::uint32_t row) {
            const QRectF cell = areaOf(window, row, 0);
            return QPointF(cell.left() - 9, cell.center().y());
        };
        for (const std::uint32_t row : {5U, 7U, 1U}) {
            clickAt(window, beside(row));
            QCOMPARE(rowsSelected(window), (Rows{row, row + 1}));
        }
        clickAt(window, beside(6), Qt::ShiftModifier); // from the second row
        QCOMPARE(rowsSelected(window), (Rows{1, 7}));
        pull(window, beside(3), beside(8) - beside(3));
        QCOMPARE(rowsSelected(window), (Rows{3, 9}));
        letGo(window, beside(8));
        // Above a column of the table in either part.
        const QRectF top = areaOf(window, 5, 1);
        clickAt(window, {top.center().x(), top.top() - 3});
        QCOMPARE(cellsSelected(window), std::size_t{10});
    }

    void aBorderOfATableInTwoColumnsKeepsTheOtherWidths() {
        MainWindow window(tableInColumns(6, true), fakeTools());
        QVERIFY(isReady(window));
        QCOMPARE(boxOf(window, 5, 0).inColumn, std::uint32_t{1});
        const auto widths = [&window] {
            std::vector<double> result;
            for (const Emu width : window.canvas().columnWidths(tableIn(window)))
                result.push_back(std::round(toPoints(width) * 2) / 2);
            return result;
        };
        put(window, 0);
        QCOMPARE(widths(), (std::vector<double>{30, 30, 30}));
        put(window, 15); // in the last row
        QCOMPARE(widths(), (std::vector<double>{30, 30, 30}));
        dragBorder(window, 0, 6);
        QCOMPARE(widthsIn(window), (std::vector<double>{36, 24, 30}));
        press(window, "undo");
        // That of the last row, in the other column.
        const QRectF cell = areaOf(window, 5, 2);
        const QPointF from(cell.left(), cell.center().y()), by(6 * window.canvas().zoom() * 96 / 72, 3);
        pull(window, from, by);
        letGo(window, from + by);
        QCOMPARE(widthsIn(window), (std::vector<double>{30, 36, 24}));
    }

    void aDragBesideTheTableSelectsMoreRowsOrColumns() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        const auto beside = [&window](std::uint32_t row) {
            const QRectF cell = areaOf(window, row, 0);
            return QPointF(cell.left() - 9, cell.center().y());
        };
        const auto above = [&window](std::uint32_t column) {
            const QRectF cell = areaOf(window, 0, column);
            return QPointF(cell.center().x(), cell.top() - 3);
        };
        const auto backwards = [](const Selection& all) { return Selection{all.head, all.anchor}; };
        pull(window, beside(0), beside(1) - beside(0));
        QCOMPARE(selection(window), allOf(window, 1, 6));
        letGo(window, beside(1));
        // Back over the first one, and to the other side of the table.
        pull(window, beside(1), beside(2) - beside(1));
        moveTo(window, beside(0) + QPointF(100, 0));
        QCOMPARE(selection(window), backwards(allOf(window, 1, 6)));
        moveTo(window, beside(1));
        QCOMPARE(selection(window), allOf(window, 4, 6));
        letGo(window, beside(1));
        moveTo(window, beside(2)); // the button is up
        QCOMPARE(selection(window), allOf(window, 4, 6));

        pull(window, above(2), above(1) - above(2));
        QCOMPARE(cellsSelected(window), std::size_t{6});
        QCOMPARE(selection(window), backwards(allOf(window, 2, 9)));
        letGo(window, above(1));

        clickAt(window, beside(1));
        clickAt(window, beside(2), Qt::ShiftModifier);
        QCOMPARE(selection(window), allOf(window, 4, 9));
        clickAt(window, beside(0), Qt::ShiftModifier); // from the same row
        QCOMPARE(selection(window), backwards(allOf(window, 1, 6)));
        put(window, 0);
        clickAt(window, beside(0), Qt::ShiftModifier); // text to there, as ever
        QCOMPARE(selection(window).anchor, (Position{paragraph(window, 0)->id, 0}));
    }

    void aDragBesideATableGoesOverPages() {
        MainWindow window(longTable(), fakeTools());
        window.resize(900, 1500);
        QVERIFY(isReady(window));
        const QPointF second = besideRow(window, 1);
        const auto dragTo = [&](std::uint32_t row, QPointF to) {
            const QPointF from = besideRow(window, row);
            pull(window, from, to - from);
            letGo(window, to);
            return rowsSelected(window);
        };
        using Rows = std::pair<std::size_t, std::size_t>;
        QCOMPARE(dragTo(1, besideRow(window, 6)), (Rows{1, 7}));
        // In one move to a page without the table.
        const std::size_t last = pageOfRow(window, 11);
        QVERIFY(last > pageOfRow(window, 1));
        send(window, QEvent::MouseButtonPress, second, 1000);
        moveTo(window, window.canvas().pageRect(last + 1).center());
        QCOMPARE(rowsSelected(window), (Rows{1, 12}));
        moveTo(window, window.canvas().pageRect(0).center());
        QCOMPARE(rowsSelected(window), (Rows{0, 2}));
        letGo(window, window.canvas().pageRect(0).center());
        // The repeated row at the top of a page is not the first one of the table.
        const std::size_t page = pageOfRow(window, 1) + 1;
        std::uint32_t top = 1;
        while (pageOfRow(window, top) < page)
            ++top;
        const QPointF onRepeated(second.x(), besideRow(window, top).y() - 10.0 * 96 / 72);
        QCOMPARE(dragTo(1, onRepeated), (Rows{1, std::size_t{top} + 1}));
        // Above columns, only the way across counts.
        const QRectF head = areaOfRow(window, 0);
        const QPointF above(head.left() + 5, head.top() - 3);
        send(window, QEvent::MouseButtonPress, above, 1000);
        moveTo(window, {above.x() + 40, window.canvas().pageRect(last + 1).center().y()});
        const auto cells = selectedCells(window.session().editor().document(), selection(window));
        QVERIFY(cells && cells->area.firstColumn == 0 && cells->area.endColumn == 2);
    }

    void shiftBesideATableGoesOnFromAMergedCell() {
        MainWindow window(longTable(true), fakeTools());
        window.resize(900, 1500);
        QVERIFY(isReady(window));
        using Rows = std::pair<std::size_t, std::size_t>;
        clickAt(window, besideRow(window, 4));
        QCOMPARE(rowsSelected(window), (Rows{4, 8}));
        clickAt(window, besideRow(window, 2), Qt::ShiftModifier);
        QCOMPARE(rowsSelected(window), (Rows{2, 8}));
    }

    void theFormatBrushPaintsARowBesideThePointer() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        put(window, 0);
        press(window, "bold");
        type(window, "x");
        put(window, 0, 1);
        window.canvas().pickFormat(false);
        const QRectF cell = areaOf(window, 1, 0);
        clickAt(window, {cell.left() - 9, cell.center().y()});
        for (std::size_t i = 1; i <= 9; ++i)
            QCOMPARE(lookAt(window, i, 0).bold.value_or(false), i >= 4 && i <= 6);
        QVERIFY(!window.canvas().isPainting());
    }

    void draggingOverCellsSelectsThem() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        const QPointF from = areaOf(window, 0, 0).center(), to = areaOf(window, 1, 1).center();
        pull(window, from, to - from);
        letGo(window, to);
        QCOMPARE(cellsSelected(window), std::size_t{4});
    }

    void arrowsWithShiftGoOnFromCellToCell() {
        TableProps props = ruled();
        props.marginStart = pt(2);
        MainWindow window(withTable(props), fakeTools());
        QVERIFY(isReady(window));
        const auto count = [&window] { return cellsSelected(window); };
        put(window, 1);
        QVERIFY(press(window, QKeySequence::SelectNextChar));
        QCOMPARE(count(), std::size_t{0}); // the letter
        QVERIFY(press(window, QKeySequence::SelectNextChar));
        QCOMPARE(count(), std::size_t{2});
        QVERIFY(press(window, QKeySequence::SelectNextLine));
        QCOMPARE(count(), std::size_t{4});
        press(window, "copy");
        QVERIFY(press(window, QKeySequence::SelectPreviousLine));
        QCOMPARE(count(), std::size_t{2});
    }

    // ---- The borders of columns ----

    void aBorderOfAColumnIsDragged() {
        for (const double zoom : {1.0, 1.7, 3.0}) {
            MainWindow window(withTable(), fakeTools());
            QVERIFY(isReady(window));
            window.canvas().setZoom(zoom);
            put(window, 0);
            dragBorder(window, 0, 12);
            QVERIFY(std::abs(widthsIn(window)[0] - 42) <= 1);
            QVERIFY(std::abs(widthsIn(window)[1] - 18) <= 1);
            QCOMPARE(widthsIn(window)[2], 30.0);
            QCOMPARE(head(window), (Position{paragraph(window, 0)->id, 0})); // the caret stays
            press(window, "undo");                                           // one step
            QCOMPARE(widthsIn(window), (std::vector<double>{30, 30, 30}));
            QVERIFY(!window.session().editor().undoLabel());
            dragBorder(window, 2, -10); // the last one changes the table
            QCOMPARE(widthsIn(window)[1], 30.0);
            QVERIFY(std::abs(widthsIn(window)[2] - 20) <= 1);
        }
    }

    void aBorderIsDraggedInATableFromRightToLeft() {
        MainWindow window(withTable(rightToLeft()), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(areaOf(window, 0, 0).left() > areaOf(window, 0, 1).left());
        dragBorder(window, 0, -12, true); // to the left
        QVERIFY(std::abs(widthsIn(window)[0] - 42) <= 1);
        QVERIFY(std::abs(widthsIn(window)[1] - 18) <= 1);
    }

    void aColumnKeepsRoomForItsPadding() {
        TableProps props = ruled();
        props.marginStart = props.marginEnd = pt(4);
        MainWindow window(withTable(props), fakeTools());
        QVERIFY(isReady(window));
        dragBorder(window, 0, -300);
        QCOMPARE(widthsIn(window), (std::vector<double>{13, 47, 30}));
        dragBorder(window, 0, 300);
        QCOMPARE(widthsIn(window), (std::vector<double>{47, 13, 30}));
    }

    void columnsThatFitTheirContentStayAsTheyAreDragged() {
        TableProps props = ruled();
        props.fixedLayout = false;
        MainWindow window(withTable(props), fakeTools());
        QVERIFY(isReady(window));
        const double before = areaOf(window, 0, 2).width();
        QVERIFY(before < 30); // as its letter needs
        dragBorder(window, 2, 20);
        const double points = (areaOf(window, 0, 2).width() - before) * 72 / 96;
        QVERIFY2(std::abs(points - 20) <= 1, qPrintable(QString::number(points)));
    }

    void whileABorderIsDraggedOnlyALineMoves() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        const Document before = window.session().editor().document();
        const QRectF cell = areaOf(window, 0, 0);
        const QPointF from(cell.right(), cell.center().y()), by(12, 0);
        const QImage old = shown(window);
        pull(window, from, by);
        QVERIFY(window.session().editor().document() == before);
        QVERIFY(shown(window) != old);
        press(window, Qt::Key_Escape);
        QCOMPARE(shown(window), old);
        letGo(window, from + by);
        QVERIFY(window.session().editor().document() == before);
        QVERIFY(!window.session().editor().undoLabel());
        // Without a move it is a click.
        clickAt(window, from);
        QVERIFY(window.session().editor().document() == before);
        QVERIFY(touchedArea(before, selection(window)).has_value());
    }

    void aClickThatShakesAtABorderPlacesTheCaret() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        put(window, 0);
        const Document before = window.session().editor().document();
        const QRectF cell = areaOf(window, 0, 0);
        const QPointF from(cell.right(), cell.center().y());
        const QPointF by(QApplication::startDragDistance() - 1, 0);
        pull(window, from, by);
        letGo(window, from + by);
        QVERIFY(window.session().editor().document() == before);
        QVERIFY(touchedArea(before, selection(window)).has_value());
        // But once it is dragged, each pixel counts.
        pull(window, from, by * 3);
        moveTo(window, from + QPointF(3, 0));
        letGo(window, from + QPointF(3, 0));
        QVERIFY(std::abs(widthsIn(window)[0] - 32.5) <= 1);
    }

    void zoomingWhileABorderIsDraggedKeepsItAtThePointer() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        const QRectF cell = areaOf(window, 0, 0);
        const QPointF from(cell.right(), cell.center().y()), to = from + QPointF(12, 0);
        pull(window, from, to - from);
        window.canvas().setZoom(2, from);
        // The pointer has not moved: that is half as far on the page.
        letGo(window, to);
        QVERIFY2(std::abs(areaOf(window, 0, 0).right() - to.x()) <= 2,
                 qPrintable(QString::number(areaOf(window, 0, 0).right() - to.x())));
    }

    void thePointerTellsWhatCanBeDone() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        const auto shapeAt = [&window](QPointF place) {
            QTest::mouseMove(window.canvas().viewport(), place.toPoint());
            return window.canvas().viewport()->cursor().shape();
        };
        const QRectF cell = areaOf(window, 0, 0);
        QCOMPARE(shapeAt(cell.center()), Qt::IBeamCursor);
        QCOMPARE(shapeAt({cell.right(), cell.center().y()}), Qt::SplitHCursor);
        QCOMPARE(shapeAt({cell.left() - 9, cell.center().y()}), Qt::ArrowCursor);
        QCOMPARE(shapeAt({cell.center().x(), cell.top() - 3}), Qt::ArrowCursor);
        QVERIFY(shapeAt({cell.left(), cell.center().y()}) != Qt::SplitHCursor); // that stays where it is
    }

    // ---- The dialog ----

    void theDialogChangesOnlyWhatIsTouched() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        const Document before = window.session().editor().document();
        select(window, allOf(window, 1, 5).anchor, allOf(window, 1, 5).head);
        QVERIFY(
            inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) { dialog.accept(); }));
        QVERIFY(!window.session().editor().undoLabel());
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            choose(dialog, "Table alignment", "Center");
            click(dialog, "Repeat as header on each page");
            click(dialog, "A row may be split between two pages");
            choose(dialog, "Vertical alignment", "Middle");
            choose(dialog, "Row height", "At least");
            fill(dialog, "Row height value", "1");
            choose(dialog, "Shading", "Yellow");
            dialog.accept();
        }));
        const Table& now = tableIn(window);
        QCOMPARE(now.props->alignment, std::optional(Alignment::Center));
        for (const std::size_t row : {0U, 1U, 2U}) {
            QCOMPARE(now.rows[row]->props->repeatAsHeader.value_or(false), row < 2);
            QCOMPARE(now.rows[row]->props->cantSplit.value_or(false), row < 2);
            QCOMPARE(now.rows[row]->props->height.has_value(), row < 2);
            QCOMPARE(now.rows[row]->cells[1]->props->shading.has_value(), row < 2);
            QVERIFY(!now.rows[row]->cells[2]->props->shading);
        }
        QCOMPARE(now.rows[0]->cells[0]->props->verticalAlignment, std::optional(VerticalAlignment::Center));
        press(window, "undo"); // one step
        QVERIFY(window.session().editor().document() == before);
    }

    void theDialogDrawsBordersAroundTheCells() {
        MainWindow window(withTable(bare()), fakeTools());
        QVERIFY(isReady(window));
        select(window, allOf(window, 1, 5).anchor, allOf(window, 1, 5).head);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            click(dialog, "Above");
            click(dialog, "Between columns");
            choose(dialog, "Border style", "Double");
            dialog.accept();
        }));
        const Table& now = tableIn(window);
        QCOMPARE(now.rows[0]->cells[0]->props->borderTop.value_or(Border()).style, BorderStyle::Double);
        QCOMPARE(now.rows[1]->cells[0]->props->borderEnd.value_or(Border()).style, BorderStyle::Double);
        QVERIFY(!now.rows[1]->cells[0]->props->borderTop && !now.rows[0]->cells[2]->props->borderTop);
        put(window, 1);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            QVERIFY(field<CheckField>(dialog, "Above").isChecked());
            QVERIFY(!field<CheckField>(dialog, "Below").isChecked());
            QVERIFY(!field<CheckField>(dialog, "Between rows").isEnabled()); // of one cell
            dialog.reject();
        }));
    }

    void leftAndRightAreThoseOfThePageInATableFromRightToLeft() {
        TableProps props = bare();
        props.rightToLeft = true;
        MainWindow window(withTable(props), fakeTools());
        QVERIFY(isReady(window));
        put(window, 2);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            QCOMPARE(field<QComboBox>(dialog, "Table alignment").currentText(), QString("Right"));
            choose(dialog, "Table alignment", "Left");
            click(dialog, "Left");
            dialog.accept();
        }));
        QCOMPARE(tableIn(window).props->alignment, std::optional(Alignment::End));
        const auto cellAt = [&window](std::size_t row, std::size_t column) {
            return *tableIn(window).rows[row]->cells[column]->props;
        };
        QCOMPARE(cellAt(0, 1).borderEnd.value_or(Border()).style, BorderStyle::Single);
        QVERIFY(!cellAt(0, 1).borderStart);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            QVERIFY(field<CheckField>(dialog, "Left").isChecked());
            QVERIFY(!field<CheckField>(dialog, "Right").isChecked());
            QCOMPARE(field<QComboBox>(dialog, "Table alignment").currentText(), QString("Left"));
            choose(dialog, "Table alignment", "Right");
            dialog.accept();
        }));
        QCOMPARE(tableIn(window).props->alignment, std::optional(Alignment::Start));
        // Of two rows, only the upper one has the line on the left.
        select(window, allOf(window, 1, 5).anchor, allOf(window, 1, 5).head);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            QCOMPARE(field<CheckField>(dialog, "Left").checkState(), Qt::PartiallyChecked);
            QCOMPARE(field<CheckField>(dialog, "Right").checkState(), Qt::Unchecked);
            choose(dialog, "Border width", "6 pt");
            dialog.accept();
        }));
        QCOMPARE(cellAt(0, 1).borderEnd.value_or(Border()).eighthPoints, 48U);
        QVERIFY(!cellAt(1, 1).borderEnd);
    }

    // Each line keeps what was not touched.
    void theDialogChangesAPartOfMixedBorders() {
        MainWindow window(withTable(bare()), fakeTools());
        QVERIFY(isReady(window));
        const Border thin{BorderStyle::Single, 4, 0, {}}, thick{BorderStyle::Dotted, 8, 0, {false, 0x00FF00}};
        const auto frame = [&window](std::size_t index, const AreaBorders& lines) {
            put(window, index);
            window.canvas().run([&](const EditContext& context) { return applyBorders(context, lines); });
        };
        // Of the cells a, b, d and e: above, a and b; between the columns, a and d; and all around e.
        frame(1, {.top = thin, .bottom = {}, .start = {}, .end = thin, .insideH = {}, .insideV = {}});
        frame(2, {.top = thick, .bottom = {}, .start = {}, .end = {}, .insideH = {}, .insideV = {}});
        frame(5, {.top = thick, .bottom = thick, .start = thick, .end = thick, .insideH = {}, .insideV = {}});
        const Document before = window.session().editor().document();
        select(window, allOf(window, 1, 5).anchor, allOf(window, 1, 5).head);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            for (const char* side : {"Above", "Below", "Right", "Between rows", "Between columns"})
                QCOMPARE(field<CheckField>(dialog, side).checkState(), Qt::PartiallyChecked);
            QVERIFY(field<QComboBox>(dialog, "Border width").isEnabled());
            choose(dialog, "Border width", "6 pt");
            dialog.accept();
        }));
        const auto wide = [](Border border) {
            border.eighthPoints = 48;
            return std::optional(border);
        };
        const auto cellAt = [&window](std::size_t row, std::size_t column) {
            return *tableIn(window).rows[row]->cells[column]->props;
        };
        const auto shown = [](const std::optional<Border>& border) { return border.value_or(Border()); };
        QCOMPARE(cellAt(0, 0).borderTop, wide(thin));
        QCOMPARE(cellAt(0, 1).borderTop, wide(thick));
        QCOMPARE(cellAt(0, 0).borderEnd, wide(thin));
        QCOMPARE(cellAt(0, 1).borderStart, wide(thin)); // the cells on both sides say the same
        QCOMPARE(cellAt(1, 0).borderEnd, wide(thick));
        for (const auto side : {&CellProps::borderTop, &CellProps::borderBottom, &CellProps::borderStart,
                                &CellProps::borderEnd})
            QCOMPARE(cellAt(1, 1).*side, wide(thick));
        QCOMPARE(cellAt(0, 1).borderBottom, wide(thick));
        QCOMPARE(cellAt(1, 2).borderStart, wide(thick));
        QCOMPARE(cellAt(2, 1).borderTop, wide(thick));
        for (const Border& none : {shown(cellAt(0, 0).borderStart), shown(cellAt(0, 0).borderBottom),
                                   shown(cellAt(1, 0).borderBottom), shown(cellAt(0, 1).borderEnd)})
            QCOMPARE(none, Border());
        press(window, "undo"); // one step
        QVERIFY(window.session().editor().document() == before);
    }

    // Each border at the line is changed for itself, whichever of the cells there has it.
    void theDialogChangesEachBorderAtOneLine() {
        const Border thin{BorderStyle::Single, 4, 0, {}},
            dotted{BorderStyle::Dotted, 12, 0, {false, 0x00FF00}};
        const auto wide = [](Border border) {
            border.eighthPoints = 48;
            return std::optional(border);
        };
        const auto documentWith = [](const auto& change) {
            const Document start = withTable(bare());
            Table changed = get<Table>(body(start), 1);
            change([&changed](std::size_t row, std::size_t index, const CellProps& props) {
                Row line = *changed.rows.at(row);
                if (props.gridSpan)
                    line.cells.erase(line.cells.begin()); // it is as wide as both together
                Cell one = *line.cells.at(index);
                one.props = ref(props);
                line.cells.at(index) = ref(std::move(one));
                changed.rows.at(row) = ref(std::move(line));
            });
            return withBody(start, body(start).replace(1, ref(std::move(changed))));
        };
        const auto widen = [](MainWindow& window, const char* line) {
            QVERIFY(inDialog<TableDialog>(window, "tableProperties", [line](TableDialog& dialog) {
                QCOMPARE(field<CheckField>(dialog, line).checkState(), Qt::PartiallyChecked);
                choose(dialog, "Border width", "6 pt");
                dialog.accept();
            }));
        };
        const auto cellAt = [](MainWindow& window, std::size_t row, std::size_t index) {
            return *tableIn(window).rows.at(row)->cells.at(index)->props;
        };

        // e is over the columns of g and h.
        MainWindow over(documentWith([&](const auto& set) {
                            set(1, 0, only(&CellProps::gridSpan, 2U));
                            set(2, 0, only(&CellProps::borderTop, thin));
                            set(2, 1, only(&CellProps::borderTop, dotted));
                        }),
                        fakeTools());
        QVERIFY(isReady(over));
        const Selection all = allOf(over, 1, 8);
        select(over, all.anchor, all.head);
        widen(over, "Between rows");
        QCOMPARE(cellAt(over, 2, 0).borderTop, wide(thin));
        QCOMPARE(cellAt(over, 2, 1).borderTop, wide(dotted));

        // The caret is in a, which goes on in d.
        MainWindow beside(documentWith([&](const auto& set) {
                              set(0, 0, only(&CellProps::verticalMerge, VerticalMerge::Start));
                              set(1, 0, only(&CellProps::verticalMerge, VerticalMerge::Continue));
                              set(0, 1, only(&CellProps::borderStart, thin));
                              set(1, 1, only(&CellProps::borderStart, dotted));
                          }),
                          fakeTools());
        QVERIFY(isReady(beside));
        put(beside, 1);
        widen(beside, "Right");
        QCOMPARE(cellAt(beside, 0, 1).borderStart, wide(thin));
        QCOMPARE(cellAt(beside, 1, 1).borderStart, wide(dotted));
    }

    // The page shows one line where the cells on both sides have borders.
    void theDialogChangesTheBorderThatShows() {
        const Border thin{BorderStyle::Single, 4, 0, {}}, blue{BorderStyle::Single, 12, 0, {false, 0x0000FF}};
        MainWindow window(withTable(bare()), fakeTools());
        QVERIFY(isReady(window));
        const auto give = [&window](std::size_t index, std::optional<Border> AreaBorders::* line,
                                    const Border& border) {
            put(window, index);
            AreaBorders lines;
            lines.*line = border;
            window.canvas().run([&](const EditContext& context) { return applyBorders(context, lines); });
        };
        give(1, &AreaBorders::end, thin);
        give(3, &AreaBorders::start, blue);
        put(window, 2);
        press(window, "deleteColumns");
        select(window, allOf(window, 1, 2).anchor, allOf(window, 1, 2).head);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            QCOMPARE(field<CheckField>(dialog, "Between columns").checkState(), Qt::Checked);
            choose(dialog, "Border width", "6 pt");
            dialog.accept();
        }));
        const Border wide{BorderStyle::Single, 48, 0, {false, 0x0000FF}};
        QCOMPARE(tableIn(window).rows[0]->cells[0]->props->borderEnd, std::optional(wide));
        QCOMPARE(tableIn(window).rows[0]->cells[1]->props->borderStart, std::optional(wide));
    }

    void theDialogSetsWidths() {
        const double unit = usualUnit().emu;
        const auto shownAs = [unit](double points) {
            return QLocale().toString(static_cast<double>(pt(points)) / unit, 'g', 6);
        };
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        put(window, 2);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [&](TableDialog& dialog) {
            fill(dialog, "Column width", shownAs(18));
            dialog.accept();
        }));
        QCOMPARE(widthsIn(window), (std::vector<double>{30, 18, 30}));
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [&](TableDialog& dialog) {
            fill(dialog, "Table width", shownAs(39)); // half
            dialog.accept();
        }));
        QCOMPARE(widthsIn(window), (std::vector<double>{15, 9, 15}));
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [&](TableDialog& dialog) {
            fill(dialog, "Column width", shownAs(1)); // no room for text
            dialog.accept();
            QVERIFY(dialog.isVisible());
            dialog.reject();
        }));
        QCOMPARE(widthsIn(window), (std::vector<double>{15, 9, 15}));
    }

    // Columns that fit their content are not as wide as the grid says.
    void theDialogKeepsTheColumnsAsTheyAreShown_data() {
        QTest::addColumn<bool>("isRightToLeft");
        QTest::newRow("from left to right") << false;
        QTest::newRow("from right to left") << true;
    }
    void theDialogKeepsTheColumnsAsTheyAreShown() {
        QFETCH(const bool, isRightToLeft);
        TableProps props = isRightToLeft ? rightToLeft() : ruled();
        props.fixedLayout = false;
        MainWindow window(withTable(props), fakeTools());
        QVERIFY(isReady(window));
        put(window, 1);
        type(window, "aaaaaaa");
        const auto shown = [&window] {
            std::vector<double> result;
            for (const std::uint32_t column : {0U, 1U, 2U})
                result.push_back(toPoints(boxOf(window, 0, column).rect.width));
            return result;
        };
        const std::vector<double> before = shown();
        QVERIFY(before[0] > 35 && before[1] < 25 && before[2] < 25);
        const double unit = usualUnit().emu;
        const QString wanted = numberText(static_cast<double>(pt(20)) / unit);
        put(window, 3);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [&](TableDialog& dialog) {
            QCOMPARE(field<NumberField>(dialog, "Column width").text(),
                     numberText(static_cast<double>(fromPoints(before[2])) / unit));
            fill(dialog, "Column width", wanted);
            dialog.accept();
        }));
        const std::vector<double> after = shown();
        QVERIFY(std::abs(after[0] - before[0]) < 0.01 && std::abs(after[1] - before[1]) < 0.01);
        QVERIFY(std::abs(after[2] - 20) < 0.4);
    }

    void theDialogKnowsTheColumnsOnEachPage() {
        Document document = longTable();
        std::vector<Block> all(body(document).begin(), body(document).end());
        Table made = *std::get<Ref<Table>>(all[7]);
        TableProps props = ruled();
        props.fixedLayout = false;
        made.props = ref(props);
        all[7] = ref(std::move(made));
        MainWindow window(withBody(document, BlockList(all)), fakeTools());
        QVERIFY(isReady(window));
        const auto [page, box] = placeOfRow(window, 11);
        QVERIFY(page > placeOfRow(window, 0).first);
        const QString shown = numberText(static_cast<double>(box->rect.width) / usualUnit().emu);
        QVERIFY(shown != numberText(static_cast<double>(pt(30)) / usualUnit().emu));
        put(window, 7 + 3 * 11 + 1);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [&](TableDialog& dialog) {
            QCOMPARE(field<NumberField>(dialog, "Column width").text(), shown);
            dialog.reject();
        }));
    }

    void withoutALayoutTheDialogShowsTheGrid() {
        TableProps props = ruled();
        props.fixedLayout = false;
        LayoutTools broken = fakeTools();
        broken.makeShaper = [] { return std::make_unique<BrokenShaper>(); };
        MainWindow window(withTable(props), broken);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        put(window, 1);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            QCOMPARE(field<NumberField>(dialog, "Column width").text(),
                     numberText(static_cast<double>(pt(30)) / usualUnit().emu));
            dialog.reject();
        }));
    }

    void onlyTheFirstRowsCanBeTheHeader() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        put(window, 5);
        QVERIFY(inDialog<TableDialog>(window, "tableProperties", [](TableDialog& dialog) {
            QVERIFY(!field<CheckField>(dialog, "Repeat as header on each page").isEnabled());
            dialog.reject();
        }));
    }

    // ---- Pasting ----

    void copiedCellsFillCells() {
        MainWindow window(withTable(), fakeTools());
        QVERIFY(isReady(window));
        select(window, allOf(window, 1, 5).anchor, allOf(window, 1, 5).head);
        press(window, "copy");
        put(window, 9);
        press(window, "paste");
        QCOMPARE(rowsIn(window), std::size_t{4});
        QCOMPARE(columnsIn(window), std::size_t{4});
        QCOMPARE(textOf(window), QString("before|a|b|c||d|e|f||g|h|a|b|||d|e|after"));
        press(window, "undo");
        QCOMPARE(rowsIn(window), std::size_t{3});
    }
};

QTEST_MAIN(TablesTest)
#include "tables_test.moc"
