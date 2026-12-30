#include "app/action_registry.h"

#include "app/clipboard.h"
#include "app/dialog_fields.h"
#include "app/document_session.h"
#include "app/icons.h"
#include "app/new_images.h"
#include "app/page_canvas.h"
#include "app/selection_ends.h"
#include "core/commands/images.h"
#include "core/commands/notes.h"
#include "core/commands/tables.h"
#include "platform/image_decoder.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QKeySequence>
#include <QList>
#include <QMenu>
#include <QMimeData>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>
#include <utility>

namespace de {

ActionRegistry::ActionRegistry(DocumentSession& session, PageCanvas& canvas, bool canSave, QObject* parent)
    : QObject(parent), session_(session), canvas_(canvas), look_(session.editor()) {
    const QString file = tr("&File"), edit = tr("&Edit"), view = tr("&View"), insert = tr("&Insert");
    addFiles(canSave);
    auto quitKeys = QKeySequence::keyBindings(QKeySequence::Quit);
    if (quitKeys.isEmpty()) // Windows has no standard Quit key
        quitKeys = {QKeySequence(Qt::CTRL | Qt::Key_Q)};
    Entry& quitting = add("quit", file, tr("&Quit"), quitKeys, {});
    quitting.startsGroup = true;
    QAction* quit = quitting.action;
    quit->setMenuRole(QAction::QuitRole);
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
    addFinding();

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
    add("goToToolbar", view, tr("Go to &Toolbar"), {QKeySequence(Qt::Key_F6)}, [this] {
        Q_EMIT toolbarWanted();
    }).startsGroup = true;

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

    add("insertTable", insert, tr("&Table…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B)},
        [this] { askForNewTable(); });
    addNotes();

    addDialogs();
    addText();
    addParagraphs();
    addPictures();
    addTables();
    addPages();
    context_ = new QMenu(&canvas_);
    context_->setAccessibleName(tr("Context menu"));
    context_->setToolTipsVisible(true);
    connect(&canvas_, &PageCanvas::contextMenuWanted, this, &ActionRegistry::showContextMenu);
    connect(&look_, &LookReader::lookChanged, this, &ActionRegistry::showState);
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &ActionRegistry::readClipboard);
    readClipboard();
}

void ActionRegistry::readClipboard() {
    const QMimeData* data = QGuiApplication::clipboard()->mimeData();
    canPastePlain_ = data && data->hasText(); // asks for no content, for which macOS may ask the user
    canPaste_ = canPastePlain_ || copiedSlice() || (data && (hasRtf(*data) || hasPicture(*data)));
    refresh();
}

void ActionRegistry::refresh() {
    look_.refresh();
    showState();
}

void ActionRegistry::showState() {
    isInTable_ = touchedArea(session_.editor().document(), session_.editor().selection()).has_value();
    for (const Entry& entry : entries_) {
        if (entry.isEnabled)
            entry.action->setEnabled(entry.isEnabled());
        if (entry.whyNot) {
            const QString reason = entry.whyNot();
            entry.action->setEnabled(reason.isEmpty());
            entry.action->setStatusTip(reason);
            QString name = entry.action->text();
            const QString tip = tr("%1 (%2)").arg(
                name.remove(QChar('&')), entry.action->shortcut().toString(QKeySequence::NativeText));
            entry.action->setToolTip(reason.isEmpty() ? tip : tr("%1: %2").arg(tip, reason));
        }
        if (entry.isChecked)
            entry.action->setChecked(entry.isChecked(look()));
    }
    for (const Choice& choice : choices_)
        choice.action->setChecked(choice.isChecked(look()));
    Q_EMIT refreshed();
}

ActionRegistry::Entry& ActionRegistry::add(const char* id, const QString& menu, const QString& text,
                                           const QList<QKeySequence>& keys, const std::function<void()>& run,
                                           std::function<bool()> isEnabled) {
    auto* action = new QAction(iconOf(id), text, this);
    action->setShortcuts(keys);
    QString name = text;
    action->setToolTip(
        tr("%1 (%2)").arg(name.remove(QChar('&')), action->shortcut().toString(QKeySequence::NativeText)));
    if (run)
        connect(action, &QAction::triggered, this, [this, run] { canvas_.holdPictures(run); });
    return entries_.emplace_back(Entry{QLatin1String(id), menu, action, std::move(isEnabled)});
}

void ActionRegistry::showContextMenu(QPoint at) {
    context_->clear(); // which keeps the actions, as they are the menu bar's
    for (const char* id : {"cut", "copy", "paste"})
        context_->addAction(action(id));
    if (isInTable_) {
        context_->addSeparator();
        for (const char* id : {"mergeCells", "splitCell"})
            context_->addAction(action(id));
    }
    const Editor& editor = session_.editor();
    if (selectedImage(editor.document(), editor.selection())) {
        context_->addSeparator();
        for (const char* id : {"image", "wrapText", "order"})
            context_->addAction(action(id));
    }
    if (action("deleteFootnote")->isEnabled()) {
        context_->addSeparator();
        context_->addAction(action("deleteFootnote"));
    }
    context_->popup(at);
}

void ActionRegistry::addNotes() {
    const QString insert = tr("&Insert");
    PageCanvas& canvas = canvas_;
    // The key that Word has for this, which also leads back from a note.
    add("insertFootnote", insert, tr("&Footnote"), {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F)}, [&canvas] {
        if (!canvas.leaveNote())
            canvas.run(insertFootnote);
        canvas.setFocus(); // the note is written on the page, also when the find bar had the focus
    });
    entries_.back().whyNot = [&canvas] {
        return canvas.edited() ? tr("A header or footer cannot have footnotes.") : QString();
    };
    add("deleteFootnote", insert, tr("Delete Foot&note"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F6)},
        [&canvas] { canvas.run(deleteFootnote); })
        .whyNot = [this] {
        const EditContext context = session_.editor().context();
        // In a note there is one, and asking the command would go through all the text at each key.
        if (noteAround(context.document, context.selection.head.block))
            return QString();
        const Result<Transaction> made = deleteFootnote(context);
        return made.ok() ? QString() : sentence(made.error().message);
    };
}

QAction* ActionRegistry::action(const char* id) const {
    return std::ranges::find(entries_, QLatin1String(id), &Entry::id)->action;
}

} // namespace de
