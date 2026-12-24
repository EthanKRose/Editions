#include "app/action_registry.h"

#include "app/clipboard.h"
#include "app/document_session.h"
#include "app/image_dialog.h"
#include "app/new_images.h"
#include "app/one_step.h"
#include "app/page_canvas.h"
#include "core/commands/format.h"
#include "core/commands/images.h"
#include "platform/image_decoder.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QKeySequence>
#include <QList>
#include <QLocale>
#include <QMimeData>
#include <QStandardPaths>
#include <QStringList>

#include <utility>

namespace de {

ActionRegistry::ActionRegistry(DocumentSession& session, PageCanvas& canvas, QObject* parent)
    : QObject(parent), session_(session) {
    const auto add = [this](const char* id, const QString& menu, const QString& text,
                            const QList<QKeySequence>& keys, const std::function<void()>& run,
                            std::function<bool()> isEnabled = {}) {
        auto* action = new QAction(text, this);
        action->setShortcuts(keys);
        if (run)
            connect(action, &QAction::triggered, this, run);
        entries_.push_back({QLatin1String(id), menu, action, std::move(isEnabled), {}});
        return action;
    };

    const QString file = tr("&File"), edit = tr("&Edit"), view = tr("&View"), insert = tr("&Insert"),
                  format = tr("F&ormat");
    auto quitKeys = QKeySequence::keyBindings(QKeySequence::Quit);
    if (quitKeys.isEmpty()) // Windows has no standard Quit key
        quitKeys = {QKeySequence(Qt::CTRL | Qt::Key_Q)};
    const QAction* quit = add("quit", file, tr("&Quit"), quitKeys, {});
    entries_.back().action->setMenuRole(QAction::QuitRole);
    // Asks every window to close first; one that refuses keeps the app open. Queued, so that no window
    // closes inside its own menu's event handler.
    connect(quit, &QAction::triggered, qApp, &QApplication::quit, Qt::QueuedConnection);

    add(
        "undo", edit, tr("&Undo"), QKeySequence::keyBindings(QKeySequence::Undo),
        [&canvas] { canvas.undo(); },
        [&canvas, &session] { return canvas.isComposing() || session.editor().undoLabel().has_value(); });
    add(
        "redo", edit, tr("&Redo"), QKeySequence::keyBindings(QKeySequence::Redo),
        [&canvas] { canvas.redo(); }, [&session] { return session.editor().redoLabel().has_value(); });
    const auto addForSelection = [&](const char* id, const QString& text, QKeySequence::StandardKey key,
                                     const std::function<void()>& run) {
        add(id, edit, text, QKeySequence::keyBindings(key), run, [&canvas, &session] {
            const Selection& selection = session.editor().selection();
            return selection.anchor != selection.head && !canvas.isComposing(); // that text replaces it
        });
    };
    addForSelection("cut", tr("Cu&t"), QKeySequence::Cut, [&canvas] { canvas.cut(); });
    addForSelection("copy", tr("&Copy"), QKeySequence::Copy, [&canvas] { canvas.copy(); });
    add(
        "paste", edit, tr("&Paste"), QKeySequence::keyBindings(QKeySequence::Paste),
        [&canvas] { canvas.paste(); }, [this] { return canPaste_; });
    add(
        "pastePlain", edit, tr("Paste as P&lain Text"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V)},
        [&canvas] { canvas.pastePlain(); }, [this] { return canPastePlain_; });
    add("selectAll", edit, tr("Select &All"), QKeySequence::keyBindings(QKeySequence::SelectAll),
        [&canvas] { canvas.selectAll(); });

    // On many keyboards, the plus without Shift is an equals sign.
    auto zoomInKeys = QKeySequence::keyBindings(QKeySequence::ZoomIn);
    if (const QKeySequence equals(Qt::CTRL | Qt::Key_Equal); !zoomInKeys.contains(equals))
        zoomInKeys += equals;
    add(
        "zoomIn", view, tr("Zoom &In"), zoomInKeys, [&canvas] { canvas.zoomIn(); },
        [&canvas] { return canvas.zoom() < PageCanvas::maxZoom; });
    add(
        "zoomOut", view, tr("Zoom &Out"), QKeySequence::keyBindings(QKeySequence::ZoomOut),
        [&canvas] { canvas.zoomOut(); }, [&canvas] { return canvas.zoom() > PageCanvas::minZoom; });
    add(
        "actualSize", view, tr("&Actual Size"), {QKeySequence(Qt::CTRL | Qt::Key_0)},
        [&canvas] { canvas.setZoom(1); }, [&canvas] { return canvas.zoom() != 1; });

    add("insertImage", insert, tr("&Image…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I)}, [&canvas] {
        QStringList patterns{QStringLiteral("*.jpg")};
        for (const QString& name : readableImageFormats())
            patterns += QStringLiteral("*.") + name.toLower();
        const QStringList files = QFileDialog::getOpenFileNames(
            &canvas, tr("Insert Images"), QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
            tr("Images (%1)").arg(patterns.join(QChar(' '))));
        if (!files.isEmpty())
            canvas.insertImages(files);
    });

    // A switch for the selected text, or at a caret for what is typed next.
    const auto addLook = [&](const char* id, const QString& text, QKeySequence::StandardKey key,
                             bool SelectionLook::* isOn, RunPropsPatch (*patchTo)(bool)) {
        QAction* action = add(id, format, text, QKeySequence::keyBindings(key), [&canvas, isOn, patchTo] {
            canvas.run(
                [&](const EditContext& context) {
                    return applyRunProps(context, patchTo(!(lookOf(context).*isOn)));
                },
                canvas.caret().affinity);
        });
        action->setCheckable(true);
        entries_.back().isChecked = [isOn](const SelectionLook& look) { return look.*isOn; };
    };
    addLook("bold", tr("&Bold"), QKeySequence::Bold, &SelectionLook::bold, [](bool isOn) {
        return RunPropsPatch().set(&RunProps::bold, isOn).set(&RunProps::boldComplex, isOn);
    });
    addLook("italic", tr("&Italic"), QKeySequence::Italic, &SelectionLook::italic, [](bool isOn) {
        return RunPropsPatch().set(&RunProps::italic, isOn).set(&RunProps::italicComplex, isOn);
    });
    addLook("underline", tr("&Underline"), QKeySequence::Underline, &SelectionLook::underline, [](bool isOn) {
        return RunPropsPatch().set(&RunProps::underline,
                                   {isOn ? UnderlineStyle::Single : UnderlineStyle::None, {}});
    });

    const auto addAlignment = [&](const char* id, const QString& text, Qt::Key key,
                                  const PageCanvas::Command& command,
                                  std::function<bool(const SelectionLook&)> isChecked) {
        QAction* action = add(id, format, text, {QKeySequence(Qt::CTRL | key)},
                              [&canvas, command] { canvas.run(command, canvas.caret().affinity); });
        action->setCheckable(true);
        entries_.back().isChecked = std::move(isChecked);
    };
    const auto addSide = [&](const char* id, const QString& text, Qt::Key key, PageSide side) {
        addAlignment(
            id, text, key, [side](const EditContext& context) { return alignTo(context, side); },
            [side](const SelectionLook& look) {
                const bool isEnd = (side == PageSide::Right) != look.isRightToLeft;
                return look.alignment == (isEnd ? Alignment::End : Alignment::Start);
            });
    };
    const auto addOther = [&](const char* id, const QString& text, Qt::Key key, Alignment alignment) {
        addAlignment(
            id, text, key,
            [alignment](const EditContext& context) {
                return applyParagraphProps(context,
                                           ParagraphPropsPatch().set(&ParagraphProps::alignment, alignment));
            },
            [alignment](const SelectionLook& look) { return look.alignment == alignment; });
    };
    addSide("alignLeft", tr("Align &Left"), Qt::Key_L, PageSide::Left);
    addOther("alignCenter", tr("Align &Center"), Qt::Key_E, Alignment::Center);
    addSide("alignRight", tr("Align &Right"), Qt::Key_R, PageSide::Right);
    addOther("justify", tr("&Justify"), Qt::Key_J, Alignment::Justify);

    const auto selected = [&canvas, &session] {
        const Editor& editor = session.editor();
        return canvas.isComposing() ? std::nullopt : selectedImage(editor.document(), editor.selection());
    };
    QAction* image = add(
        "image", format, tr("I&mage…"), {QKeySequence(Qt::ALT | Qt::Key_Return)},
        [&canvas, selected] {
            const std::optional<SelectedImage> old = selected();
            if (!old)
                return;
            ImageDialog dialog(old->image->width, old->image->height,
                               QString::fromStdU16String(old->image->altText), QLocale::system(), &canvas);
            if (dialog.exec() != QDialog::Accepted)
                return;
            canvas.run(
                [&dialog](const EditContext& context) {
                    return inOneStep(context, {[&](const EditContext& now) {
                                                   return resizeImage(now, dialog.imageWidth(),
                                                                      dialog.imageHeight());
                                               },
                                               [&](const EditContext& now) {
                                                   return setImageText(now, dialog.text().toStdU16String());
                                               }});
                },
                canvas.caret().affinity);
        },
        [selected] { return selected().has_value(); });
    // Not inside the event of the mouse, which the dialog would hold up.
    connect(&canvas, &PageCanvas::pictureActivated, image, &QAction::trigger, Qt::QueuedConnection);
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &ActionRegistry::readClipboard);
    readClipboard();
}

void ActionRegistry::readClipboard() {
    const QMimeData* data = QGuiApplication::clipboard()->mimeData();
    canPastePlain_ = data && data->hasText(); // asks for no content, for which macOS may ask the user
    canPaste_ = canPastePlain_ || copiedSlice() || (data && hasPicture(*data));
    refresh();
}

void ActionRegistry::refresh() {
    const EditContext context = session_.editor().context();
    if (Seen now{context.selection, context.typingProps, context.document.stories, context.document.styles};
        seen_ != now) { // and not while the user scrolls
        look_ = lookOf(context);
        seen_ = std::move(now);
    }
    for (const Entry& entry : entries_) {
        if (entry.isEnabled)
            entry.action->setEnabled(entry.isEnabled());
        if (entry.isChecked)
            entry.action->setChecked(entry.isChecked(look_));
    }
}

} // namespace de
