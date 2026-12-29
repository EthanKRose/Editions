#include "app/file_saver.h"

#include "app/document_session.h"
#include "app/loss_texts.h"
#include "app/main_window.h"
#include "app/paper.h"
#include "core/derived/field_values.h"
#include "io/pdf/pdf_exporter.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <new>
#include <utility>
#include <vector>

namespace de {

struct FileSaver::Task {
    Kind kind = Kind::Document;
    QString target;
    std::optional<FileStamp> known; // see replaceFile()
    StateId state;
    ExportContext context; // of a document
    FileWriter write;
    FileCheck check;
    std::shared_ptr<const WrittenFile> written;
    std::optional<Replaced> replaced;
    std::optional<Error> error;
};

FileSaver::FileSaver(DocumentSession& session, FileTools tools, QWidget* window)
    : QObject(window), session_(session), tools_(std::move(tools)), window_(window) {}

QString FileSaver::title() const {
    const QString& path = session_.file().path;
    return path.isEmpty() ? tr("Untitled") : QFileInfo(path).completeBaseName();
}

QString FileSaver::target() const { return task_ ? task_->target : nextTarget_; }

QString FileSaver::doing() const {
    if (!task_)
        return {};
    return (task_->kind == Kind::Pdf ? tr("“%1” is being written…") : tr("“%1” is being saved…"))
        .arg(shownName(task_->target));
}

int FileSaver::ask(QDialog& dialog) {
    const auto restore = qScopeGuard([this, before = std::exchange(isAsking_, true)] {
        isAsking_ = before;
        Q_EMIT changed();
    });
    Q_EMIT changed();
    return dialog.exec();
}

// ---- What the user asks for ----

void FileSaver::save() {
    if (isBusy() || isAsking_)
        return;
    const FileState& file = session_.file();
    // Without a format, as after a crash, nobody knows what a file with another ending is.
    if (file.path.isEmpty() || (!file.format && !hasKnownEnding(file.path)))
        saveTo(Kind::Document);
    else
        begin(Kind::Document, file.path);
}

void FileSaver::saveAs() { saveTo(Kind::Document); }
void FileSaver::saveCopy() { saveTo(Kind::Copy); }
void FileSaver::exportPdf() { saveTo(Kind::Pdf); }

void FileSaver::saveTo(Kind kind) {
    if (isBusy() || isAsking_)
        return;
    if (const QString target = askForPlace(kind); !target.isEmpty())
        begin(kind, target);
}

void FileSaver::print() {
    if (isBusy() || isAsking_)
        return;
    const auto restore = qScopeGuard([this] { isAsking_ = false; });
    isAsking_ = true;
    printDocument(session_, tools_, title(), window_);
}

QString FileSaver::askForPlace(Kind kind, std::optional<FileFormat> format) {
    const QString& own = session_.file().path;
    struct Choice {
        FileFormat format;
        QString end, filter;
    };
    const std::vector<Choice> formats{{FileFormat::Docx, "docx", tr("Word documents (*.docx)")},
                                      {FileFormat::Rtf, "rtf", tr("Rich text (*.rtf)")},
                                      {FileFormat::Text, "txt", tr("Plain text (*.txt)")},
                                      {FileFormat::Markdown, "md", tr("Markdown (*.md)")}};
    const Choice pdf{{}, "pdf", tr("PDF files (*.pdf)")};
    const FileFormat first = format.value_or(contextFor(own).format);
    const Choice* chosen = &pdf;
    if (kind != Kind::Pdf)
        chosen = &*std::ranges::find(formats, first, &Choice::format);
    QFileDialog dialog(window_,
                       kind == Kind::Pdf    ? tr("Export as PDF")
                       : kind == Kind::Copy ? tr("Save a Copy")
                                            : tr("Save As"),
                       own.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                     : QFileInfo(own).absolutePath());
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    if (kind == Kind::Pdf) {
        dialog.setNameFilter(pdf.filter);
    } else {
        QStringList filters;
        for (const Choice& each : formats)
            filters += each.filter;
        dialog.setNameFilters(filters);
        dialog.selectNameFilter(chosen->filter);
        connect(&dialog, &QFileDialog::filterSelected, &dialog, [&](const QString& filter) {
            if (const auto found = std::ranges::find(formats, filter, &Choice::filter);
                found != formats.end())
                chosen = &*found;
            dialog.setDefaultSuffix(chosen->end);
        });
    }
    dialog.setDefaultSuffix(chosen->end);
    dialog.selectFile((kind == Kind::Copy ? tr("%1 copy").arg(title()) : title()) + QChar('.') + chosen->end);
    if (ask(dialog) != QDialog::Accepted || dialog.selectedFiles().isEmpty())
        return {};
    QString target = QFileInfo(dialog.selectedFiles().constFirst()).absoluteFilePath();
    const QString ending = QChar('.') + chosen->end;
    // The end of another format that was typed counts.
    if (!target.endsWith(ending, Qt::CaseInsensitive) &&
        (kind == Kind::Pdf || (formatOf(target) == FileFormat::Docx &&
                               !target.endsWith(QLatin1String(".docx"), Qt::CaseInsensitive)))) {
        target += ending;                // the dialog takes the 2 of "Chapter 1.2" for one
        if (QFileInfo::exists(target)) { // which the dialog has not asked about
            QMessageBox box(QMessageBox::Warning, tr("Editions"),
                            tr("“%1” is there already.").arg(shownName(target)), QMessageBox::Cancel,
                            window_);
            box.setTextFormat(Qt::PlainText);
            box.setInformativeText(tr("If you replace it, what is in it now is lost."));
            const QPushButton* replacing = box.addButton(tr("Replace"), QMessageBox::AcceptRole);
            box.setDefaultButton(QMessageBox::Cancel);
            ask(box);
            if (box.clickedButton() != replacing)
                return {};
        }
    }
    const MainWindow* other = MainWindow::showing(target);
    if (!other || (other == window_ && kind != Kind::Pdf))
        return target;
    QMessageBox box(
        QMessageBox::Warning, tr("Editions"),
        tr("“%1” is open in Editions. Nothing was written. Choose another name.").arg(shownName(target)),
        QMessageBox::Ok, window_);
    ask(box);
    return {};
}

// ---- The steps ----

void FileSaver::begin(Kind kind, const QString& target) {
    const FileState& file = session_.file();
    const bool isOwn = isSameFile(target, file.path);
    if (kind == Kind::Copy && isOwn)
        kind = Kind::Document;
    auto task = std::make_shared<Task>();
    task->kind = kind;
    task->target = target;
    if (isOwn)
        task->known = file.stamp;
    if (kind == Kind::Pdf) {
        const auto restore = qScopeGuard([this] {
            isAsking_ = false;
            nextTarget_.clear();
        });
        isAsking_ = true;
        nextTarget_ = target;
        if (!waitForPages(session_, window_))
            return;
        task->write = [layout = session_.layout().state(), name = QFileInfo(target).completeBaseName()](
                          ByteSink& sink, const CancelToken& cancel) {
            return PdfExporter(layout).write(layout.document, {{}, name.toStdU16String()}, sink, cancel);
        };
    } else {
        const SaveSnapshot snapshot = session_.editor().takeSaveSnapshot();
        task->state = snapshot.state;
        Q_EMIT snapshotTaken();
        task->context = contextFor(target);
        // Nobody waits for the layout. Until it is done, the numbers in the file stay.
        if (const LayoutController& layout = session_.layout();
            layout.isSettled() && layout.state().document == snapshot.document)
            task->context.pageValues = layout.state().derived.pageValues;
        task->write = [document = snapshot.document, write = tools_.write,
                       context = task->context](ByteSink& sink, const CancelToken& cancel) {
            ExportContext now = context;
            now.fields = computeFieldValues(document);
            return write(document, now, sink, cancel);
        };
        if (tools_.verify)
            task->check = [document = snapshot.document, verify = tools_.verify,
                           context = task->context](ByteSource& source, const CancelToken& cancel) {
                return verify(document, context, source, cancel);
            };
    }
    task_ = std::move(task);
    stop_ = {};
    if (kind == Kind::Document && isOwn && !agreesToMissingPart()) {
        end();
        return;
    }
    work(
        [folder = tools_.ownFolder](Task& now, const CancelToken& cancel) {
            auto written = writeFile(folder, now.write, now.check, cancel);
            if (written)
                now.written = std::move(written).value();
            else
                now.error = written.error();
        },
        &FileSaver::afterWriting);
    Q_EMIT changed();
}

void FileSaver::work(const std::function<void(Task&, const CancelToken&)>& step, void (FileSaver::*then)()) {
    job_.start(
        [task = task_, step, cancel = stop_.get_token()](const std::stop_token&) {
            try {
                step(*task, cancel);
            } catch (const std::bad_alloc&) {
                task->error.reset(); // no error says that the memory did not suffice
            } catch (const std::exception& e) {
                task->error = Error{ErrorCode::InvalidArgument, e.what(), {}};
            }
        },
        [this, then] { (this->*then)(); });
}

void FileSaver::afterWriting() {
    if (!task_->written)
        tellFailure();
    else if (task_->kind == Kind::Pdf || agreesToLosses())
        replace();
    else
        end();
}

ExportContext FileSaver::contextFor(const QString& target) const {
    const FileState& file = session_.file();
    ExportContext context;
    context.title = title().toStdU16String();
    context.format = isSameFile(target, file.path) && file.format ? *file.format : formatOf(target);
    context.form = file.form;
    // Elsewhere the addresses of the pictures would lead nowhere.
    if (QFileInfo(target).absoluteDir() != QFileInfo(file.path).absoluteDir())
        context.form.pictures.clear();
    return context;
}

void FileSaver::replace() {
    if (task_->kind != Kind::Pdf) {
        // A copy may have got another format than what was written, or lie in another folder.
        const ExportContext wanted = contextFor(task_->target);
        if (wanted.format != task_->context.format ||
            wanted.form.pictures.size() != task_->context.form.pictures.size()) {
            const std::shared_ptr<const Task> before = task_;
            begin(before->kind, before->target);
            return;
        }
    }
    task_->error.reset();
    task_->replaced.reset();
    work(
        [beforeReplacing = tools_.beforeReplacing](Task& now, const CancelToken& cancel) {
            const auto replaced = replaceFile(*now.written, now.target, now.known, cancel, beforeReplacing);
            if (replaced)
                now.replaced = replaced.value();
            else
                now.error = replaced.error();
        },
        &FileSaver::afterReplacing);
}

void FileSaver::afterReplacing() {
    const std::shared_ptr<Task> task = task_;
    if (!task->replaced) {
        tellFailure();
        return;
    }
    if (!task->replaced->isDone) {
        task->known = task->replaced->now; // to replace this one, but not yet another
        if (agreesTo(tr("Another program has changed “%1” since you opened or saved it.")
                         .arg(shownName(task->target)),
                     tr("If you replace it, those changes are lost. A copy leaves the file as it is."),
                     tr("Replace")))
            replace();
        else
            end();
        return;
    }

    const LossReport report = task->written->report;
    FileState& file = session_.file();
    if (task->kind == Kind::Document) {
        file.path = task->target;
        file.stamp = task->replaced->now;
        file.isPartial = false;
        file.missing.clear();
        file.format = task->context.format;
        file.form = task->context.form;
        if (file.format != FileFormat::Markdown) { // it has never had them
            file.form.frontMatter.clear();
            file.form.definitions.clear();
        }
        session_.editor().markSaved(task->state);
        addRecentFile(file.path);
        Q_EMIT saved();
    }
    end();
    Q_EMIT done((task->kind == Kind::Pdf    ? tr("“%1” was written.")
                 : task->kind == Kind::Copy ? tr("A copy was saved as “%1”.")
                                            : tr("“%1” was saved."))
                    .arg(shownName(task->target)),
                task->kind == Kind::Pdf ? report : LossReport());
}

void FileSaver::end() {
    task_.reset();
    Q_EMIT changed();
}

// ---- Questions ----

bool FileSaver::turnInto(Kind kind, std::optional<FileFormat> format) {
    const QString target = askForPlace(kind, format);
    if (target.isEmpty())
        return false;
    task_->target = target;
    if (isSameFile(target, session_.file().path)) { // so it is a save, with the questions of one
        task_->kind = Kind::Document;
        task_->known = session_.file().stamp;
        return agreesToMissingPart();
    }
    task_->kind = kind;
    task_->known.reset();
    return true;
}

bool FileSaver::agreesToMissingPart() {
    return !session_.file().isPartial ||
           agreesTo(tr("A part of “%1” was damaged when it was opened, and is missing here.")
                        .arg(shownName(task_->target)),
                    tr("If you save, the file has only what you see now. A copy leaves the file as it is."),
                    tr("Save"));
}

bool FileSaver::agreesTo(const QString& text, const QString& more, const QString& yes) {
    QMessageBox box(QMessageBox::Warning, tr("Editions"), text, QMessageBox::Cancel, window_);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(more);
    const QPushButton* agree = box.addButton(yes, QMessageBox::AcceptRole);
    QPushButton* copy = box.addButton(tr("Save a Copy…"), QMessageBox::ActionRole);
    box.setDefaultButton(copy);
    ask(box);
    return box.clickedButton() == agree || (box.clickedButton() == copy && turnInto(Kind::Copy));
}

bool FileSaver::agreesToLosses() {
    std::vector<LossItem>& accepted = session_.file().acceptedLosses;
    const auto isKnown = [&](const LossItem& item) {
        return std::ranges::any_of(accepted, [&](const LossItem& each) {
            return each.code == item.code && each.detail == item.detail;
        });
    };
    std::vector<LossItem> lost = itemsOf(task_->written->report, LossSeverity::Lost);
    lost.insert(lost.end(), session_.file().missing.begin(), session_.file().missing.end());
    if (std::ranges::all_of(lost, isKnown))
        return true;

    ListDialog dialog(tr("What the File Will Not Have"),
                      tr("“%1” cannot hold everything that is in this document. Your file has not been "
                         "changed yet. This would be missing in it:")
                          .arg(shownName(task_->target)),
                      linesOf(lost), window_);
    auto* again = new QCheckBox(tr("Do not ask &again for this document"));
    static_cast<QVBoxLayout*>(dialog.layout())->insertWidget(2, again);
    constexpr int asCopy = 2, asWord = 3; // other results than those of QDialog
    dialog.buttons().addButton(tr("Save"), QDialogButtonBox::AcceptRole);
    if (task_->kind == Kind::Document && !session_.file().path.isEmpty())
        connect(dialog.buttons().addButton(tr("Save a Copy…"), QDialogButtonBox::ActionRole),
                &QPushButton::clicked, &dialog, [&dialog] { dialog.done(asCopy); });
    const FileFormat format = task_->context.format;
    if (format != FileFormat::Docx)
        connect(dialog.buttons().addButton(tr("Save as Word Document…"), QDialogButtonBox::ActionRole),
                &QPushButton::clicked, &dialog, [&dialog] { dialog.done(asWord); });
    dialog.buttons().addButton(QDialogButtonBox::Cancel)->setDefault(true);
    const int answer = ask(dialog);
    if (answer == asWord) // another format is written anew, and then has its own losses
        return turnInto(task_->kind, FileFormat::Docx) &&
               (contextFor(task_->target).format != format || agreesToLosses());
    if (answer == QDialog::Rejected || (answer == asCopy && !turnInto(Kind::Copy)))
        return false;
    if (again->isChecked())
        accepted.insert(accepted.end(), lost.begin(), lost.end());
    return answer != asCopy || task_->kind == Kind::Copy || agreesToLosses();
}

void FileSaver::tellFailure() {
    const std::shared_ptr<Task> task = task_;
    end();
    if (stop_.stop_requested()) {
        Q_EMIT done(tr("Stopped. “%1” is as it was.").arg(shownName(task->target)), {});
        return;
    }
    const Error error = task->error.value_or(Error{ErrorCode::OutOfMemory, "out of memory", {}});
    QMessageBox box(
        QMessageBox::Warning, tr("Editions"),
        (task->kind == Kind::Pdf ? tr("“%1” was not written: %2.") : tr("“%1” was not saved: %2."))
            .arg(shownName(task->target), QString::fromStdString(error.message)),
        QMessageBox::Close, window_);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(tr("What was in that place before is unchanged, and the document in this window "
                              "still has everything."));
    // Only if the place was the trouble.
    const QPushButton* elsewhere =
        task->written ? box.addButton(tr("Choose Another Place…"), QMessageBox::AcceptRole) : nullptr;
    ask(box);
    if (elsewhere && box.clickedButton() == elsewhere)
        saveTo(task->kind);
}

// ---- Before the window closes ----

bool FileSaver::waitUntilIdle() {
    if (!isBusy())
        return true;
    QProgressDialog progress(doing(), tr("Cancel"), 0, 0, window_);
    progress.setWindowModality(Qt::WindowModal);
    QEventLoop loop;
    connect(&progress, &QProgressDialog::canceled, &loop, [this] { cancel(); });
    connect(this, &FileSaver::changed, &loop, [&] {
        progress.setVisible(isBusy() && !isAsking_);
        if (!isBusy())
            loop.quit();
    });
    progress.show();
    while (isBusy()) // again if it was sent to another place
        loop.exec();
    return !stop_.stop_requested();
}

bool FileSaver::hasToFinish() const {
    return isBusy() || isAsking_ || (tools_.canSave() && session_.editor().isModified());
}

bool FileSaver::finish() {
    if (isAsking_ || !waitUntilIdle())
        return false;
    if (!tools_.canSave() || !session_.editor().isModified())
        return true;
    QMessageBox box(
        QMessageBox::Warning, tr("Editions"),
        tr("Do you want to save the changes in “%1”?")
            .arg(session_.file().path.isEmpty() ? tr("Untitled") : shownName(session_.file().path)),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, window_);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(tr("They are lost if you do not save them."));
    box.setDefaultButton(QMessageBox::Save);
    const int answer = ask(box);
    if (answer == QMessageBox::Discard)
        return true;
    if (answer != QMessageBox::Save)
        return false;
    save();
    return waitUntilIdle() && !session_.editor().isModified();
}

} // namespace de
