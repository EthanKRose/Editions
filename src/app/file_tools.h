#pragma once

#include "core/base/result.h"
#include "io/base/byte_stream.h"
#include "io/base/cancel_token.h"
#include "io/base/exporter.h"
#include "io/base/file_format.h"
#include "io/base/importer.h"
#include "io/base/limits.h"
#include "io/markdown/markdown_importer.h"

#include <QString>
#include <QStringList>

#include <chrono>
#include <functional>

class QMimeData;
class QPrinter;
class QWidget;

namespace de {

// What a window works on files with; tests bring their own. A plain value.
struct FileTools {
    FileTools(); // all formats that Editions has

    // All three run on a worker. The last argument gives the pictures that a Markdown file names.
    std::function<Result<ImportResult>(FileFormat, ByteSource&, const Limits&, const CancelToken&,
                                       const PictureLoader&)>
        import;
    // Writes a file of the format in the context, and looks whether what was written is this document. While
    // `write` is empty, the app cannot save, and shows nothing that has to do with it.
    std::function<Result<LossReport>(const Document&, const ExportContext&, ByteSink&, const CancelToken&)>
        write;
    std::function<Result<void>(const Document&, const ExportContext&, ByteSource&, const CancelToken&)>
        verify;
    // Lets the user choose a printer, and which of so many pages. False: the user does not want to print.
    std::function<bool(QPrinter&, int pages, QWidget*)> askForPrinter;
    Limits limits;
    QString ownFolder; // where files are written and checked before they go to their place
    // Where changed documents are kept in case the app ends unexpectedly. Empty: nowhere.
    QString recoveryFolder;
    std::chrono::milliseconds autosaveDelay{15'000}; // after the first change, and then between two copies
    // For tests: on the worker, right before a file for recovery takes its place.
    std::function<void(const QString& path)> beforeRecoveryRename;
    // The same before a save puts its file in the place of the old one; see replaceFile().
    std::function<void()> beforeReplacing;

    bool canSave() const { return write != nullptr; }
};

// The format to write a file of this name in: .docx if the ending is none of those that Editions writes.
FileFormat formatOf(const QString& path);
// Whether the ending says so, and not only for want of another one.
bool hasKnownEnding(const QString& path);

QString shownName(const QString& path); // without the folder
bool isSameFile(const QString& a, const QString& b);

// The files on this computer that are documents, by their names, also of kinds that Editions refuses.
QStringList documentsIn(const QMimeData& data);

// The files that were opened or saved last, the newest first; from the settings of the user.
QStringList recentFiles();
void addRecentFile(const QString& path);
void removeRecentFile(const QString& path);

} // namespace de
