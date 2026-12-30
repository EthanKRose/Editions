// What the MainWindow does with files and other windows.
#include "app/action_registry.h"
#include "app/autosave.h"
#include "app/file_opener.h"
#include "app/file_saver.h"
#include "app/loss_texts.h"
#include "app/main_window.h"
#include "app/message_bar.h"
#include "app/page_canvas.h"
#include "app/recovery_dialog.h"
#include "app/recovery_entry.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMessageBox>
#include <QStandardPaths>
#include <QStatusBar>

#include <algorithm>
#include <chrono>
#include <utility>

namespace de {

namespace {

// Quit goes on when the window that asks now has closed.
bool& isQuitWanted() {
    static bool isWanted = false;
    return isWanted;
}

} // namespace

void MainWindow::connectFiles() {
    connect(actions_, &ActionRegistry::fileWanted, this, &MainWindow::act);
    connect(actions_, &ActionRegistry::recentFileWanted, this,
            [this](const QString& path) { open(path, true); });
    connect(canvas_, &PageCanvas::documentsDropped, this, &MainWindow::openMany);
    connect(opener_, &FileOpener::changed, this, &MainWindow::showWork);
    connect(opener_, &FileOpener::opened, this,
            [this](const std::shared_ptr<const OpenedFile>& file) { present(*file); });
    connect(opener_, &FileOpener::failed, this, &MainWindow::tell);
    connect(saver_, &FileSaver::changed, this, [this] {
        actions_->setWriting(saver_->isBusy());
        actions_->readRecent();
        showTitle();
        showWork();
    });
    connect(saver_, &FileSaver::done, this, &MainWindow::tellWritten);
    connect(saver_, &FileSaver::snapshotTaken, autosave_, &Autosave::saveBegins);
    connect(saver_, &FileSaver::saved, autosave_, &Autosave::saveSucceeded);
    connect(autosave_, &Autosave::works, warning_, &QWidget::hide);
    connect(autosave_, &Autosave::failed, this, [this](const QString& why) {
        warning_->say(
            tr("Editions cannot keep a copy of your changes: %1. If it ended unexpectedly now, they "
               "would be lost. Save the document.")
                .arg(why),
            {{tr("Save"), [this] { act(FileAction::Save); }}, {tr("Close"), [this] { warning_->hide(); }}});
    });
    for (const MessageBar* bar : {work_, notice_, warning_})
        connect(bar, &MessageBar::left, this, [this] { canvas_->setFocus(); });
    patience_.setSingleShot(true);
    patience_.setInterval(std::chrono::milliseconds{300});
    connect(&patience_, &QTimer::timeout, this, [this] {
        const bool isReading = !opener_->current().isEmpty();
        if (isReading || saver_->isBusy())
            work_->say(isReading ? tr("“%1” is being opened…").arg(shownName(opener_->current()))
                                 : saver_->doing(),
                       {{tr("Stop"), [this] {
                             opener_->cancel();
                             saver_->cancel();
                         }}});
    });
}

void MainWindow::showTitle() {
    const QString& path = session_.file().path;
    // Qt puts the sign of the system for unsaved changes in the place of [*].
    QString name = path.isEmpty() ? tr("Untitled") : shownName(path);
    name.replace(QLatin1String("[*]"), QLatin1String("[*][*]")); // which gives one of them as text
    setWindowTitle(
        (fileTools_.canSave() ? tr("%1[*] – Editions") : tr("%1[*] – Editions (preview: cannot save)"))
            .arg(name));
    setWindowModified(session_.editor().isModified());
}

void MainWindow::showWork() {
    if (opener_->current().isEmpty() && !saver_->isBusy()) {
        patience_.stop();
        work_->hide();
        if (hasOpenedOthers_ && isBlank() && !QApplication::activeModalWidget()) // which would go with it
            close();
    } else if (work_->isVisible()) {
        patience_.start(0); // another file
    } else if (!patience_.isActive()) {
        patience_.start();
    }
}

// ---- Windows ----

QList<MainWindow*> MainWindow::all() {
    QList<MainWindow*> result;
    for (QWidget* each : QApplication::topLevelWidgets())
        if (auto* window = qobject_cast<MainWindow*>(each); window && window->isVisible())
            result += window;
    return result;
}

MainWindow* MainWindow::showing(const QString& path) {
    for (MainWindow* each : all())
        if (isSameFile(each->session_.file().path, path) || isSameFile(each->saver_->target(), path))
            return each;
    return nullptr;
}

bool MainWindow::isBlank() {
    return session_.file().path.isEmpty() && !session_.editor().isModified() && !canvas_->isInserting() &&
           !canvas_->isComposing() && session_.editor().document() == newDocument();
}

MainWindow& MainWindow::openWindow(Document document, FileState file) {
    auto* window = new MainWindow(std::move(document), layoutTools_, fileTools_);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->session_.file() = std::move(file);
    window->showTitle();
    window->resize(size());
    constexpr int step = 24; // so that both can be seen
    window->move(isBlank() ? pos() : pos() + QPoint(step, step));
    window->show();
    window->activateWindow();
    return *window;
}

void MainWindow::act(FileAction what) {
    canvas_->endComposition(); // its text belongs to the document
    switch (what) {
    case FileAction::New:
        openWindow(newDocument());
        break;
    case FileAction::Open:
        askForFiles();
        break;
    case FileAction::Close: // not inside the event of its own menu
        QMetaObject::invokeMethod(this, &QWidget::close, Qt::QueuedConnection);
        break;
    case FileAction::Save:
        saver_->save();
        break;
    case FileAction::SaveAs:
        saver_->saveAs();
        break;
    case FileAction::SaveCopy:
        saver_->saveCopy();
        break;
    case FileAction::ExportPdf:
        saver_->exportPdf();
        break;
    case FileAction::Print:
        saver_->print();
        break;
    }
}

// With Ctrl and Alt, AltGr on Windows types a character, which must not be lost to a shortcut. Qt asks the
// field with the focus and then what it lies in, so this holds for every one of the window.
bool MainWindow::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        const auto& key = static_cast<const QKeyEvent&>(*event);
        if (key.modifiers().testFlags(Qt::ControlModifier | Qt::AltModifier) && isTyped(key)) {
            event->accept();
            return true;
        }
    }
    return QMainWindow::event(event);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (QApplication::activeModalWidget()) { // it lives on the stack of code that needs the window
        event->ignore();
        return;
    }
    canvas_->endComposition();
    if (hasAgreedToClose_ || !saver_->hasToFinish()) {
        opener_->cancel();
        autosave_->discard();
        return;
    }
    // It asks and waits later: Qt takes a window as closed that is still inside this event, and would let
    // the app end around the question.
    event->ignore();
    if (!std::exchange(isClosing_, true))
        QMetaObject::invokeMethod(this, &MainWindow::finishAndClose, Qt::QueuedConnection);
}

void MainWindow::finishAndClose() {
    hasAgreedToClose_ = saver_->finish();
    isClosing_ = false;
    const bool goesOnToQuit = std::exchange(isQuitWanted(), false) && hasAgreedToClose_;
    if (hasAgreedToClose_)
        close();
    hasAgreedToClose_ = false;
    if (goesOnToQuit)
        QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
}

bool MainWindow::canQuit() {
    const QList<MainWindow*> windows = all();
    if (std::ranges::any_of(windows, &MainWindow::isClosing_)) {
        isQuitWanted() = true;
        return false;
    }
    if (QApplication::activeModalWidget()) // it waits for an answer
        return false;
    for (MainWindow* each : windows) {
        each->canvas_->endComposition(); // its text belongs to the document
        if (each->saver_->hasToFinish()) {
            isQuitWanted() = true;
            each->close();
            return false;
        }
    }
    return true;
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::ActivationChange && isActiveWindow() && actions_)
        actions_->readRecent(); // other windows have opened files
    QMainWindow::changeEvent(event);
}

// ---- Opening ----

void MainWindow::askForFiles() {
    const QStringList recent = recentFiles();
    const QString& own = session_.file().path;
    const QString folder = !own.isEmpty() ? QFileInfo(own).absolutePath()
                           : !recent.isEmpty()
                               ? QFileInfo(recent.constFirst()).absolutePath()
                               : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    for (const QString& path : QFileDialog::getOpenFileNames(
             this, tr("Open"), folder,
             tr("Documents (*.docx *.dotx *.rtf *.txt *.md *.markdown);;All files (*)")))
        open(path, true);
}

void MainWindow::openMany(const QStringList& files) {
    for (const QString& path : files)
        open(path, false);
}

void MainWindow::open(const QString& path, bool isChosen) {
    if (MainWindow* other = showing(QFileInfo(path).absoluteFilePath())) {
        other->raise();
        other->activateWindow();
        hasOpenedOthers_ = hasOpenedOthers_ || other != this;
        showWork();
        return;
    }
    opener_->open(path, isChosen);
}

void MainWindow::present(const OpenedFile& file) {
    if (MainWindow* other = showing(file.path)) { // it was asked for twice
        other->activateWindow();
        return;
    }
    FileState state;
    if (!file.content.isTemplate)
        state = {file.path, file.stamp, file.content.isPartial, {}, {}};
    state.format = file.format;
    state.form = file.content.form;
    // What a save would ruin, although the document shows it: such as HTML, which it writes as text,
    // or characters whose encoding was guessed.
    if (file.format != FileFormat::Docx)
        for (LossItem item : file.content.report.items)
            if (item.severity == LossSeverity::Lost ||
                (item.severity == LossSeverity::Approximated && item.code != LossCode::LinkedPicture)) {
                item.severity = LossSeverity::Lost;
                state.missing.push_back(std::move(item));
            }
    MainWindow& window = openWindow(file.content.document, std::move(state));
    addRecentFile(file.path);
    window.actions_->readRecent();
    actions_->readRecent();
    hasOpenedOthers_ = true;
    window.sayAtOpening(openingNotice(file.content), file.content.report);
}

void MainWindow::sayAtOpening(const QString& text, const LossReport& report) {
    if (text.isEmpty())
        return;
    std::vector<MessageBar::Button> buttons;
    if (!report.items.empty())
        buttons.emplace_back(tr("Details…"), [this, text, items = LossReport(report)] {
            showItems(tr("About This File"), text, items);
        });
    buttons.emplace_back(tr("Close"), [this] { notice_->hide(); });
    notice_->say(text, buttons);
}

void MainWindow::showItems(const QString& title, const QString& text, const LossReport& report) {
    ListDialog dialog(title, text, linesOf(report.items), this);
    dialog.buttons().addButton(QDialogButtonBox::Close);
    dialog.exec();
}

void MainWindow::tell(const QString& path, const QString& why) {
    if (!QFileInfo::exists(path)) {
        removeRecentFile(path);
        actions_->readRecent();
    }
    QMessageBox box(QMessageBox::Warning, tr("Editions"),
                    tr("“%1” was not opened: %2.").arg(shownName(path), why), QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(QFileInfo::exists(path)
                               ? tr("Nothing in the file was changed. If the program that made it can open "
                                    "it, save it there as a .docx file without a password.")
                               : tr("It may have another name now, or be in another folder."));
    box.exec();
}

void MainWindow::tellWritten(const QString& text, const LossReport& missing) {
    statusBar()->showMessage(text);
    const std::vector<LossItem> lost = itemsOf(missing, LossSeverity::Lost);
    if (lost.empty())
        return;
    QString more = tr("%1 It does not have everything: %2 missing.").arg(text, thingsIn(lost));
    notice_->say(more, {{tr("Details…"),
                         [this, more, all = missing] { showItems(tr("Missing in the File"), more, all); }},
                        {tr("Close"), [this] { notice_->hide(); }}});
}

// ---- After a crash ----

void MainWindow::offerRecovery() {
    std::vector<std::shared_ptr<RecoveryEntry>> found = RecoveryEntry::findAll(fileTools_.recoveryFolder);
    if (found.empty())
        return;
    {
        RecoveryDialog dialog(std::move(found), fileTools_, this);
        connect(&dialog, &RecoveryDialog::opened, this, &MainWindow::presentRecovered);
        dialog.exec();
    }
    showWork(); // it closes if it is not needed
}

void MainWindow::presentRecovered(const std::shared_ptr<RecoveryEntry>& entry, const OpenedFile& file) {
    FileState state = entry->fileOf(file.content.document);
    state.isPartial = state.isPartial || file.content.isPartial;
    QString text =
        tr("Editions ended unexpectedly. This is the copy that it had kept of “%1”. It is not saved "
           "yet.")
            .arg(state.path.isEmpty() ? tr("Untitled") : shownName(state.path));
    if (showing(state.path)) { // so it cannot have that file as well
        state.path.clear();
        state.stamp.reset();
        text += QChar(' ') + tr("The file itself is open in another window, so this is a new document.");
    }
    if (!entry->belongsTo(file.stamp.hash))
        text += QChar(' ') + tr("It ended while it was writing the copy, so something may be missing that is "
                                "not named here.");
    ImportResult content = file.content;
    content.report.items.insert(content.report.items.end(), state.missing.begin(), state.missing.end());
    if (const QString more = openingNotice(content); !more.isEmpty())
        text += QChar(' ') + more;

    MainWindow& window = openWindow(content.document, std::move(state));
    window.session_.editor().markSaved({}); // no version is
    window.autosave_->goOnWith(entry);
    window.showView();
    window.sayAtOpening(text, content.report);
    hasOpenedOthers_ = true;
}

// ---- Files that are dropped beside the pages ----

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!documentsIn(*event->mimeData()).isEmpty() && event->possibleActions().testFlag(Qt::CopyAction)) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    event->setDropAction(Qt::CopyAction);
    event->accept();
    openMany(documentsIn(*event->mimeData()));
}

} // namespace de
