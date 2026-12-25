#include "app/file_tools.h"

#include "app/new_images.h"
#include "io/docx/docx_exporter.h"
#include "io/docx/docx_importer.h"
#include "io/docx/docx_verifier.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMimeData>
#include <QPrintDialog>
#include <QPrinter>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>

namespace de {

namespace {

constexpr qsizetype mostRecent = 10;
const QString& recentKey() {
    static const QString key = QStringLiteral("recentFiles");
    return key;
}
// The format is the usual one of the system, unless a test has set another.
QSettings settings() {
    return QSettings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("Editions"),
                     QStringLiteral("Editions"));
}

Result<ImportResult> importFile(FileFormat format, ByteSource& source, const Limits& limits,
                                const CancelToken& cancel) {
    if (format == FileFormat::Docx)
        return DocxImporter().read(source, limits, cancel);
    return Error{ErrorCode::InvalidArgument, "Editions opens .docx files only", {}};
}

bool askTheSystem(QPrinter& printer, int pages, QWidget* parent) {
    QPrintDialog dialog(&printer, parent);
    dialog.setMinMax(1, pages);
    dialog.setOption(QAbstractPrintDialog::PrintPageRange);
    return dialog.exec() == QDialog::Accepted;
}

Result<LossReport> exportDocx(const Document& document, const ExportContext& context, ByteSink& sink,
                              const CancelToken& cancel) {
    ExportContext now = context;
    if (now.time.empty())
        now.time = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
    return DocxExporter().write(document, now, sink, cancel);
}

} // namespace

FileTools::FileTools()
    : import(importFile), write(exportDocx), verify(verifyDocx), askForPrinter(askTheSystem),
      ownFolder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                QStringLiteral("/writing")),
      recoveryFolder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                     QStringLiteral("/recovery")) {}

QString shownName(const QString& path) { return QFileInfo(path).fileName().simplified(); }

bool isSameFile(const QString& a, const QString& b) {
    if (a.isEmpty() || b.isEmpty() || a == b)
        return !a.isEmpty() && !b.isEmpty();
    const QFileInfo first(a), second(b);
    if (first.exists() || second.exists())
        return first.exists() && second.exists() && first == second;
    // Qt takes any two that do not exist for the same.
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    constexpr Qt::CaseSensitivity rule = Qt::CaseInsensitive; // as most disks there
#else
    constexpr Qt::CaseSensitivity rule = Qt::CaseSensitive;
#endif
    const auto folderOf = [](const QFileInfo& file) {
        const QString real = file.absoluteDir().canonicalPath();
        return real.isEmpty() ? file.absolutePath() : real;
    };
    return first.fileName().compare(second.fileName(), rule) == 0 && folderOf(first) == folderOf(second);
}

QStringList documentsIn(const QMimeData& data) {
    static const QStringList ends{QStringLiteral("docx"), QStringLiteral("dotx"), QStringLiteral("docm"),
                                  QStringLiteral("dotm"), QStringLiteral("doc")};
    QStringList result;
    for (const QString& path : localFiles(data))
        if (ends.contains(QFileInfo(path).suffix(), Qt::CaseInsensitive))
            result += path;
    return result;
}

QStringList recentFiles() { return settings().value(recentKey()).toStringList(); }

void addRecentFile(const QString& path) {
    QStringList files = recentFiles();
    files.removeAll(path);
    files.prepend(path);
    settings().setValue(recentKey(), files.first(std::min(files.size(), mostRecent)));
}

void removeRecentFile(const QString& path) {
    QStringList files = recentFiles();
    files.removeAll(path);
    settings().setValue(recentKey(), files);
}

} // namespace de
