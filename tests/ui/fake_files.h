#pragma once

#include "app/autosave.h"
#include "app/file_tools.h"
#include "app/main_window.h"
#include "ui/editing.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPrinter>
#include <QProgressDialog>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QVBoxLayout>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Files for the tests of the window, all of them in a folder of the test.
namespace de::test {

// What the test decides about the reader and the writer below. Read on a worker.
struct FileFate {
    std::atomic<bool> isHeld = false; // the work waits
    std::atomic<bool> hasBegun = false;
    LossReport report;                          // of either
    bool isPartial = false, isTemplate = false; // of the reader
    std::function<void()> afterReading;         // by the reader, on its worker
    std::optional<Error> failure, badlyWritten; // of the writer, and of the check after it
};

// A format of its own: the word TEST and a line for each paragraph. It stands in for .docx.
class FakeFiles {
public:
    FakeFiles() = default;
    // Before the folder goes, everything ends that may still write there: windows that delete themselves, and
    // copies for recovery, for which no window waits.
    ~FakeFiles() {
        if (!qApp) // a static one: the end of the application has waited for all
            return;
        QList<MainWindow*> windows; // first, as each has menus that are such widgets too
        for (QWidget* each : QApplication::topLevelWidgets())
            if (auto* window = qobject_cast<MainWindow*>(each);
                window && window->testAttribute(Qt::WA_DeleteOnClose))
                windows += window;
        qDeleteAll(windows);
        qDeleteAll(qApp->findChildren<Autosave*>(Qt::FindDirectChildrenOnly));
    }
    FakeFiles(const FakeFiles&) = delete;
    FakeFiles(FakeFiles&&) = delete;
    FakeFiles& operator=(const FakeFiles&) = delete;
    FakeFiles& operator=(FakeFiles&&) = delete;

    QTemporaryDir directory;
    std::shared_ptr<FileFate> fate = std::make_shared<FileFate>();

    QString path(const QString& name) const { return directory.filePath(name); }
    // Its path.
    QString put(const QString& name, const QByteArray& bytes) const {
        QFile file(path(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
            qFatal("no file");
        return file.fileName();
    }
    QByteArray contentOf(const QString& name) const {
        QFile file(path(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    QStringList names() const { return QDir(directory.path()).entryList(QDir::Files); }
    void clear() const {
        for (const QString& each : names())
            QFile::remove(path(each));
    }

    FileTools tools() const {
        FileTools result;
        result.ownFolder = path("own");
        result.recoveryFolder = path("recovery");
        result.import = [chosen = fate](FileFormat, ByteSource& source, const Limits& limits,
                                        const CancelToken& cancel,
                                        const PictureLoader&) -> Result<ImportResult> {
            wait(*chosen, cancel);
            const auto bytes = readAll(source, limits.docxFile, cancel);
            if (!bytes)
                return bytes.error();
            if (chosen->afterReading)
                chosen->afterReading();
            const QString all = QString::fromUtf8(reinterpret_cast<const char*>(bytes.value().data()),
                                                  static_cast<qsizetype>(bytes.value().size()));
            if (!all.startsWith("TEST"))
                return Error{ErrorCode::InvalidArgument, "the file is damaged", {}};
            std::vector<Block> list;
            for (const QString& line : all.split('\n').mid(1)) {
                Paragraph made = p(line.toStdU16String());
                made.id = {list.size() + 1};
                list.push_back(block(std::move(made)));
            }
            ImportResult content{withBody(pages(p()), BlockList(list)), chosen->report};
            content.isPartial = chosen->isPartial;
            content.isTemplate = chosen->isTemplate;
            return content;
        };
        result.write = [chosen = fate](const Document& document, const ExportContext&, ByteSink& sink,
                                       const CancelToken& cancel) -> Result<LossReport> {
            wait(*chosen, cancel);
            QByteArray text = "TEST";
            for (const Leaf& leaf : Leaves(document).all)
                if (leaf.paragraph)
                    text += '\n' + QString::fromStdU16String((*leaf.paragraph)->text).toUtf8();
            if (const auto done = sink.write(std::as_bytes(std::span(text))); !done)
                return done.error();
            if (chosen->failure)
                return *chosen->failure;
            return chosen->report;
        };
        result.verify = [chosen = fate](const Document&, const ExportContext&, ByteSource&,
                                        const CancelToken&) -> Result<void> {
            if (chosen->badlyWritten)
                return *chosen->badlyWritten;
            return {};
        };
        // Nothing is printed: the pages go to a file.
        result.askForPrinter = [out = path("printed.pdf")](QPrinter& printer, int, QWidget* parent) {
            QDialog dialog(parent);
            dialog.setObjectName("printers");
            auto* column = new QVBoxLayout(&dialog);
            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            column->addWidget(buttons);
            QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
            QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            printer.setOutputFormat(QPrinter::PdfFormat);
            printer.setOutputFileName(out);
            return dialog.exec() == QDialog::Accepted;
        };
        return result;
    }

private:
    static void wait(FileFate& fate, const CancelToken& cancel) {
        fate.hasBegun = true;
        while (fate.isHeld && !cancel.stop_requested())
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
};

// Closes all windows but this one.
inline void closeOthers(const MainWindow* window = nullptr) {
    for (MainWindow* each : MainWindow::all())
        if (each != window)
            each->hide(), each->deleteLater();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

// The button with this text. False: there is none.
inline bool clickOn(const QDialog& dialog, const QString& button) {
    for (QAbstractButton* each : dialog.findChildren<QAbstractButton*>())
        if (each->text().remove(QChar('&')) == button) {
            each->click();
            return true;
        }
    return false;
}

// Answers the dialogs that come up, in this order, whoever opens them. One that nobody expects is closed.
class Answers : public QObject {
public:
    using Act = std::function<void(QDialog&)>;

    Answers() {
        connect(&watch_, &QTimer::timeout, this, &Answers::look);
        watch_.start(1);
    }
    Answers& then(Act act) {
        waiting_.push_back(std::move(act));
        return *this;
    }
    // Presses the button with this text.
    Answers& press(const QString& button) {
        return then([this, button](QDialog& dialog) {
            if (!clickOn(dialog, button))
                problems += "no button " + button;
        });
    }
    // Types the path into a dialog for files and accepts it.
    Answers& choose(const QString& path) {
        return then([path](QDialog& dialog) {
            dialog.findChild<QLineEdit*>()->setText(path);
            QMetaObject::invokeMethod(&dialog, "accept");
        });
    }

    QStringList said; // by the message boxes
    QStringList problems;
    bool areEmpty() const { return waiting_.empty() && !QApplication::activeModalWidget(); }
    bool areDone() {
        if (!waiting_.empty())
            problems += "a dialog did not come";
        for (const QString& each : std::as_const(problems))
            qInfo("%s", qPrintable(each));
        return problems.isEmpty();
    }

private:
    void look() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog || dialog == last_ || qobject_cast<QProgressDialog*>(dialog))
            return;
        if (!dialog->isActiveWindow()) { // else keys go to the window behind it
            dialog->activateWindow();
            return;
        }
        last_ = dialog;
        connect(dialog, &QObject::destroyed, this, [this, dialog] {
            if (last_ == dialog)
                last_ = nullptr;
        });
        if (const auto* box = qobject_cast<QMessageBox*>(dialog))
            said += box->text() + " " + box->informativeText();
        if (waiting_.empty()) {
            problems +=
                "an unexpected dialog: " + dialog->windowTitle() + (said.isEmpty() ? "" : said.last());
            dialog->reject();
            return;
        }
        // Not here, as it can open another dialog, and a timer does not come again inside of itself.
        QTimer::singleShot(0, dialog, [act = std::move(waiting_.front()), dialog] { act(*dialog); });
        waiting_.erase(waiting_.begin());
    }

    std::vector<Act> waiting_;
    const QDialog* last_ = nullptr;
    QTimer watch_;
};

} // namespace de::test
