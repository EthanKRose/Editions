#pragma once

#include "app/file_tools.h"
#include "core/base/result.h"
#include "platform/background_job.h"
#include "platform/file_service.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>
#include <stop_token>
#include <vector>

namespace de {

// A file that was read.
struct OpenedFile {
    QString path; // absolute
    ImportResult content;
    FileStamp stamp;
    FileFormat format = FileFormat::Docx;
};

// Reads files on a worker, one after the other. For the thread of the user interface. Destroying it stops
// what it does.
class FileOpener : public QObject {
    Q_OBJECT

public:
    explicit FileOpener(FileTools tools, QObject* parent = nullptr);
    ~FileOpener() override { stop_.request_stop(); }
    FileOpener(const FileOpener&) = delete;
    FileOpener(FileOpener&&) = delete;
    FileOpener& operator=(const FileOpener&) = delete;
    FileOpener& operator=(FileOpener&&) = delete;

    // `isChosen`: the user has chosen it with a dialog, or in the system. Others are refused if they are on a
    // network share, where Windows would log in.
    void open(const QString& path, bool isChosen);
    void cancel();                                    // all of them
    QString current() const { return current_.path; } // empty: nothing is being read

Q_SIGNALS:
    void changed(); // current() is another one
    void opened(const std::shared_ptr<const de::OpenedFile>& file);
    void failed(const QString& path, const QString& why); // a part of a sentence

private:
    struct Wanted {
        QString path;
        bool isChosen = false;
    };
    void next();

    FileTools tools_;
    std::vector<Wanted> waiting_;
    Wanted current_;
    std::stop_source stop_;
    BackgroundJob job_; // the last member, so that it ends first
};

} // namespace de
