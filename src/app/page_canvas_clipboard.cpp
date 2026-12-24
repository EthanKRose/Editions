// The part of PageCanvas that copies and pastes.
#include "app/clipboard.h"
#include "app/page_canvas.h"
#include "core/commands/text.h"

#include <QGuiApplication>
#include <QMimeData>
#include <QString>
#include <QStringView>

#include <cstddef>
#include <memory>
#include <new>

namespace de {

bool PageCanvas::copy() {
    endComposition();
    const Editor& editor = session_.editor();
    if (editor.selection().anchor == editor.selection().head)
        return false;
    try {
        if (!copyToClipboard(copySlice(editor.document(), editor.selection()))) {
            Q_EMIT message(tr("Nothing was copied: another program is using the clipboard."));
            return false;
        }
    } catch (const std::bad_alloc&) {
        Q_EMIT message(tr("Nothing was copied: out of memory."));
        return false;
    }
    return true;
}

void PageCanvas::cut() {
    if (copy())
        run([](const EditContext& context) { return deleteSelection(context, DeleteUnit::GraphemeBefore); });
}

void PageCanvas::paste() {
    const std::shared_ptr<const Slice> slice = copiedSlice();
    if (!slice) {
        if (!pastePicture())
            pastePlain();
        return;
    }
    DropReport dropped;
    const bool isDone = run([&](const EditContext& context) { return pasteSlice(context, *slice, &dropped); },
                            Affinity::Before);
    if (isDone && !dropped.empty())
        Q_EMIT message(tr("Left out: %1.").arg(describe(dropped)));
}

void PageCanvas::pastePlain(QClipboard::Mode from) {
    const QMimeData* found = QGuiApplication::clipboard()->mimeData(from);
    if (!found || !found->hasText())
        return;
    run(
        [found](const EditContext& context) {
            const QString text = found->text(); // not copied again, as it may be very long
            return pasteText(context, {QStringView(text).utf16(), static_cast<std::size_t>(text.size())});
        },
        Affinity::Before);
}

} // namespace de
