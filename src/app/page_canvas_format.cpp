// The part of PageCanvas that paints formatting with the mouse, and that knows what the Tab key means.
#include "app/page_canvas.h"
#include "core/commands/list.h"
#include "core/commands/tables.h"
#include "core/commands/text.h"

#include <QCursor>

#include <optional>

namespace de {

// ---- Painting a format ----

void PageCanvas::takeBrush(Brush brush) {
    brush_ = brush;
    viewport()->setCursor(isPainting() ? Qt::CrossCursor : Qt::IBeamCursor);
    Q_EMIT viewChanged();
}

void PageCanvas::pickFormat(bool isLasting) {
    endComposition();
    if (isPainting() && !isLasting) {
        takeBrush(Brush::None);
        return;
    }
    picked_ = copyFormat(session_.editor().context());
    takeBrush(isLasting ? Brush::Lasting : Brush::Once);
}

void PageCanvas::paintFormat() {
    if (!picked_)
        return;
    run([this](const EditContext& context) { return pasteFormat(context, *picked_); }, affinity_);
    if (brush_ == Brush::Once)
        takeBrush(Brush::None);
}

// ---- The Tab key ----

// At the start of a list item and over several it changes the level, in a table it goes to the next cell, and
// elsewhere it is text.
void PageCanvas::typeTab(bool isBack) {
    endComposition();
    const Document& document = session_.editor().document();
    const Selection selection = session_.editor().selection();
    if (!selectedCells(document, selection) &&
        (startsListItem(document, selection) || touchesListItems(document, selection))) {
        run([isBack](const EditContext& now) { return changeListLevel(now, isBack ? -1 : 1); }, affinity_);
    } else if (touchedArea(document, selection)) {
        session_.layout().ensureLaidOut(selection.head);
        const Geometry geometry(session_.layout().state());
        const std::optional<Selection> cell = geometry.cellBeside(selection.head, !isBack);
        if (cell)
            select(cell->anchor, {cell->head, Affinity::Before});
        else if (!isBack)
            addRow();
    } else if (!isBack) {
        insertTab();
    }
}

void PageCanvas::insertTab() {
    run([](const EditContext& now) { return insertText(now, u"\t"); }, Affinity::Before);
}

// Below the last one, from which the Tab key goes on into it.
void PageCanvas::addRow() {
    const Position last = session_.editor().selection().head;
    const bool isDone = run([last](const EditContext& now) -> Result<Transaction> {
        return insertRows({now.document,
                           {last, last},
                           now.tracking,
                           now.author,
                           now.clock,
                           now.ids,
                           now.typingProps,
                           now.wallClock},
                          RowSide::Below);
    });
    if (!isDone)
        return;
    session_.layout().ensureLaidOut(session_.editor().selection().head);
    if (const std::optional<Selection> first = Geometry(session_.layout().state()).cellBeside(last, true))
        select(first->anchor, {first->head, Affinity::Before});
}

} // namespace de
