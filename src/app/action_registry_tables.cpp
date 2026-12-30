// The menu Table of the ActionRegistry, and what inserts a table.
#include "app/action_registry.h"
#include "app/document_session.h"
#include "app/page_canvas.h"
#include "app/table_dialog.h"
#include "app/table_size.h"
#include "core/commands/tables.h"

#include <QKeySequence>
#include <QString>

#include <optional>

namespace de {

void ActionRegistry::addTables() {
    const QString table = tr("&Table");
    PageCanvas& canvas = canvas_;
    const auto isInTable = [this] { return isInTable_; };
    const auto addCommand = [&](const char* id, const QString& text, const QKeySequence& keys,
                                const PageCanvas::Command& command) -> Entry& {
        return add(id, table, text, {keys}, [&canvas, command] { canvas.run(command); }, isInTable);
    };
    const auto rows = [](RowSide side) {
        return [side](const EditContext& context) { return insertRows(context, side); };
    };
    const auto columns = [](ColumnSide side) {
        return [side](const EditContext& context) { return insertColumns(context, side); };
    };
    // F8 is for rows and F2 for columns: with Shift before, with Ctrl away, and with both to select.
    addCommand("insertRowsAbove", tr("Insert Rows &Above"), Qt::SHIFT | Qt::Key_F8, rows(RowSide::Above));
    addCommand("insertRowsBelow", tr("Insert Rows &Below"), Qt::Key_F8, rows(RowSide::Below));
    addCommand("insertColumnsLeft", tr("Insert Columns &Left"), Qt::SHIFT | Qt::Key_F2,
               columns(ColumnSide::Left));
    addCommand("insertColumnsRight", tr("Insert Columns &Right"), Qt::Key_F2, columns(ColumnSide::Right));
    addCommand("deleteRows", tr("&Delete Rows"), Qt::CTRL | Qt::Key_F8, deleteRows).startsGroup = true;
    addCommand("deleteColumns", tr("Delete &Columns"), Qt::CTRL | Qt::Key_F2, deleteColumns);
    const auto addSelecting = [&](const char* id, const QString& text, const QKeySequence& keys,
                                  PageCanvas::TablePart part) -> Entry& {
        return add(id, table, text, {keys}, [&canvas, part] { canvas.selectInTable(part); }, isInTable);
    };
    addSelecting("selectRows", tr("Select R&ows"), Qt::CTRL | Qt::SHIFT | Qt::Key_F8,
                 PageCanvas::TablePart::Rows)
        .startsGroup = true;
    addSelecting("selectColumns", tr("Select Col&umns"), Qt::CTRL | Qt::SHIFT | Qt::Key_F2,
                 PageCanvas::TablePart::Columns);
    addSelecting("selectTable", tr("&Select Table"), Qt::CTRL | Qt::SHIFT | Qt::Key_A,
                 PageCanvas::TablePart::Table);
    add(
        "tableProperties", table, tr("Table &Properties…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R)},
        [this] { askForTable(); }, isInTable)
        .startsGroup = true;
    // What these two cannot do is what the commands themselves say, so that it is said once.
    const auto whyNot = [this](bool isOneCell, const auto& command) {
        return [this, isOneCell, command] {
            const EditContext context = session_.editor().context();
            const std::optional<TableArea> area = touchedArea(context.document, context.selection);
            if (area && area->isOneCell == isOneCell)
                return QString();
            QString why = QString::fromStdString(command(context).error().message);
            why.front() = why.front().toUpper();
            return why + QChar('.');
        };
    };
    Entry& merge = add("mergeCells", table, tr("&Merge Cells"), {QKeySequence(Qt::SHIFT | Qt::Key_F7)},
                       [this] { runUntracked(mergeCells); });
    merge.startsGroup = true;
    merge.whyNot = whyNot(false, mergeCells);
    add("splitCell", table, tr("Split C&ell…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F7)}, [this] {
        askForSplit();
    }).whyNot = whyNot(true, [](const EditContext& context) { return splitCell(context, 1, 1); });
}

void ActionRegistry::askForSplit() {
    canvas_.endComposition();
    SplitCellDialog dialog(session_.editor().context(), &canvas_);
    if (dialog.exec() == QDialog::Accepted)
        runUntracked([&dialog](const EditContext& now) { return dialog.change(now); });
}

void ActionRegistry::askForNewTable() {
    canvas_.endComposition();
    InsertTableDialog dialog(&canvas_);
    if (dialog.exec() == QDialog::Accepted)
        canvas_.run(
            [&dialog](const EditContext& now) { return insertTable(now, dialog.rows(), dialog.columns()); });
}

void ActionRegistry::askForTable() {
    canvas_.endComposition();
    const EditContext context = session_.editor().context();
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return;
    TableDialog dialog(context, *area, canvas_.columnWidths(*area->table), &canvas_);
    if (dialog.exec() == QDialog::Accepted)
        canvas_.run([&dialog](const EditContext& now) { return dialog.change(now); },
                    canvas_.caret().affinity);
}

} // namespace de
