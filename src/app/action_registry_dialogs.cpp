// The dialogs of the ActionRegistry that change formatting.
#include "app/action_registry.h"
#include "app/document_session.h"
#include "app/font_dialog.h"
#include "app/page_canvas.h"
#include "app/paragraph_dialog.h"
#include "app/styles_dialog.h"
#include "core/commands/format.h"

#include <QDialog>
#include <QKeySequence>

namespace de {

void ActionRegistry::addDialogs() {
    const QString format = tr("F&ormat");
    add("font", format, tr("&Font…"), {QKeySequence(Qt::CTRL | Qt::Key_D)}, [this] { askForFont(); });
    add("paragraph", format, tr("P&aragraph…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P)},
        [this] { askForParagraph(); });
    add("styles", format, tr("St&yles…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T)},
        [this] { askForStyles(); });
}

void ActionRegistry::askForFont() {
    canvas_.endComposition();
    const EditContext context = session_.editor().context();
    FontDialog dialog(context.document, textLookOf(context), &canvas_);
    if (dialog.exec() == QDialog::Accepted)
        canvas_.run([&dialog](const EditContext& now) { return applyRunProps(now, dialog.patch()); },
                    canvas_.caret().affinity);
}

void ActionRegistry::askForParagraph() {
    canvas_.endComposition();
    const EditContext context = session_.editor().context();
    ParagraphDialog dialog(context.document, textLookOf(context), &canvas_);
    if (dialog.exec() == QDialog::Accepted)
        canvas_.run([&dialog](const EditContext& now) { return dialog.change(now); },
                    canvas_.caret().affinity);
}

void ActionRegistry::askForStyles() {
    canvas_.endComposition();
    const EditContext context = session_.editor().context();
    StylesDialog dialog(context, textLookOf(context).paragraph.style.value_or(StyleId()), &canvas_);
    if (dialog.exec() == QDialog::Accepted)
        canvas_.run([&dialog](const EditContext& now) { return dialog.change(now); },
                    canvas_.caret().affinity);
}

} // namespace de
