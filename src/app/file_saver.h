#pragma once

#include "app/file_tools.h"
#include "core/edit/editor.h"
#include "platform/background_job.h"
#include "platform/file_service.h"

#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>

class QDialog;
class QWidget;

namespace de {

class DocumentSession;

// Writes the document of a window to files (docs/SPEC.md 8.7): .docx, RTF, text, Markdown and PDF.
// The work is done on a worker; the questions come in between. For the thread of the user interface.
// Destroying it stops what it does, and then the file is as it was.
class FileSaver : public QObject {
    Q_OBJECT

public:
    // The session and the window must outlive it.
    FileSaver(DocumentSession& session, FileTools tools, QWidget* window);
    ~FileSaver() override { stop_.request_stop(); }
    FileSaver(const FileSaver&) = delete;
    FileSaver(FileSaver&&) = delete;
    FileSaver& operator=(const FileSaver&) = delete;
    FileSaver& operator=(FileSaver&&) = delete;

    // Each may ask, and ends before the file is written. Nothing while it is busy.
    void save(); // where it was, or if that is nowhere, as saveAs()
    void saveAs();
    void saveCopy(); // the document stays that of its file
    void exportPdf();
    void print(); // ends when all is printed
    void cancel() { stop_.request_stop(); }
    bool isBusy() const { return task_ != nullptr; }
    QString target() const; // what it is about to write; empty: nothing
    QString doing() const;  // for the user, while it is busy
    // Whether finish() would ask or wait.
    bool hasToFinish() const;
    // Before the window closes, but not inside its event: waits for what it does, and asks about changes that
    // are not saved. False if the window has to stay.
    bool finish();

Q_SIGNALS:
    void changed();       // isBusy(), or the state of the file
    void snapshotTaken(); // of the document, to write it into a .docx file
    void saved();         // that snapshot is in the file of the document now
    void done(const QString& text, const de::LossReport& missing); // what to tell; missing is of a PDF file

private:
    enum class Kind : std::uint8_t { Document, Copy, Pdf };
    struct Task;

    void saveTo(Kind kind); // asks for the place
    // `format`: chosen at first; empty: that of the document.
    QString askForPlace(Kind kind, std::optional<FileFormat> format = {});
    void begin(Kind kind, const QString& target);
    void work(const std::function<void(Task&, const CancelToken&)>& step, void (FileSaver::*then)());
    void afterWriting();
    void replace();
    // How to write the document to this place.
    ExportContext contextFor(const QString& target) const;
    void afterReplacing();
    void end();
    void tellFailure();
    bool waitUntilIdle(); // false: the user has stopped it
    QString title() const;
    int ask(QDialog& dialog);
    // Asks whether to go on as planned, or with a copy in another place. False: neither.
    bool agreesTo(const QString& text, const QString& more, const QString& yes);
    bool agreesToMissingPart(); // of the own file
    bool agreesToLosses();
    // Another place, chosen now. False: none.
    bool turnInto(Kind kind, std::optional<FileFormat> format = {});

    DocumentSession& session_;
    FileTools tools_;
    QWidget* window_;
    std::shared_ptr<Task> task_; // null: nothing to do
    QString nextTarget_;         // until there is a task for it
    bool isAsking_ = false;
    std::stop_source stop_;
    BackgroundJob job_; // the last member, so that it ends first
};

} // namespace de
