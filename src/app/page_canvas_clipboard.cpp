// The part of PageCanvas that copies and pastes.
#include "app/clipboard.h"
#include "app/new_images.h"
#include "app/page_canvas.h"
#include "core/commands/text.h"

#include <QGuiApplication>
#include <QMimeData>
#include <QString>
#include <QStringView>

#include <cstddef>
#include <memory>
#include <new>
#include <optional>
#include <string>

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
    if (const std::shared_ptr<const Slice> slice = copiedSlice())
        paste(*slice);
    else if (!pasteRtf() && !pastePicture())
        pastePlain();
}

bool PageCanvas::paste(const Slice& slice, const LossReport& read) {
    DropReport dropped;
    if (!run([&](const EditContext& context) { return pasteSlice(context, slice, &dropped); },
             Affinity::Before))
        return false;
    if (const QString left = describe(dropped, read); !left.isEmpty())
        Q_EMIT message(tr("Left out: %1.").arg(left));
    return true;
}

bool PageCanvas::pasteRtf() {
    const QMimeData* offered = QGuiApplication::clipboard()->mimeData();
    if (!offered || !hasRtf(*offered) || !localFiles(*offered).isEmpty()) // files count more
        return false;
    try {
        if (offered->hasText() && isTooLongToPaste(offered->text()))
            return false; // pastePlain() says so
        endComposition();
        const std::optional<RtfPiece> piece = rtfFrom(*offered, session_.editor().document());
        if (!piece)
            return false;
        if (const std::u16string text = plainText(piece->slice); isTooLongToPaste(text)) {
            run([&text](const EditContext& context) { return pasteText(context, text); }, Affinity::Before);
            return true;
        }
        return paste(piece->slice, piece->report);
    } catch (const std::bad_alloc&) {
        return false; // the plain text needs less
    }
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
