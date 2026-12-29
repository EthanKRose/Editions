#include "app/file_tools.h"

#include "app/document_session.h"
#include "app/new_images.h"
#include "io/docx/docx_exporter.h"
#include "io/docx/docx_importer.h"
#include "io/docx/docx_verifier.h"
#include "io/markdown/markdown_exporter.h"
#include "io/rtf/rtf_exporter.h"
#include "io/rtf/rtf_importer.h"
#include "io/text/text_exporter.h"
#include "io/text/text_importer.h"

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
                                const CancelToken& cancel, const PictureLoader& pictures) {
    switch (format) {
    case FileFormat::Docx:
        return DocxImporter().read(source, limits, cancel);
    case FileFormat::Markdown:
        return MarkdownImporter(newDocument(), pictures).read(source, limits, cancel);
    case FileFormat::Text:
        return TextImporter(newDocument()).read(source, limits, cancel);
    case FileFormat::Rtf:
        return RtfImporter(newDocument()).read(source, limits, cancel);
    }
    return Error{ErrorCode::InvalidArgument, "Editions does not know this format", {}}; // never
}

bool askTheSystem(QPrinter& printer, int pages, QWidget* parent) {
    QPrintDialog dialog(&printer, parent);
    dialog.setMinMax(1, pages);
    dialog.setOption(QAbstractPrintDialog::PrintPageRange);
    return dialog.exec() == QDialog::Accepted;
}

Result<LossReport> exportFile(const Document& document, const ExportContext& context, ByteSink& sink,
                              const CancelToken& cancel) {
    if (context.format == FileFormat::Markdown)
        return MarkdownExporter().write(document, context, sink, cancel);
    ExportContext now = context;
    if (now.time.empty())
        now.time = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
    auto report = context.format == FileFormat::Text  ? TextExporter().write(document, now, sink, cancel)
                  : context.format == FileFormat::Rtf ? RtfExporter().write(document, now, sink, cancel)
                                                      : DocxExporter().write(document, now, sink, cancel);
    if (report && !context.form.frontMatter.empty())
        report.value().add(LossSeverity::Lost, LossCode::MarkupAsText, u"front matter");
    if (report && !context.form.definitions.empty())
        report.value().add(LossSeverity::Lost, LossCode::MarkupAsText, u"link definitions that nothing uses");
    return report;
}

Result<void> verifyFile(const Document& document, const ExportContext& context, ByteSource& source,
                        const CancelToken& cancel) {
    if (context.format == FileFormat::Markdown)
        return verifyMarkdown(document, context, source, cancel);
    if (context.format == FileFormat::Text)
        return verifyText(document, source, cancel, context);
    if (context.format == FileFormat::Rtf)
        return verifyRtf(document, source, cancel, context);
    return verifyDocx(document, source, cancel);
}

} // namespace

FileTools::FileTools()
    : import(importFile), write(exportFile), verify(verifyFile), askForPrinter(askTheSystem),
      ownFolder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                QStringLiteral("/writing")),
      recoveryFolder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                     QStringLiteral("/recovery")) {}

FileFormat formatOf(const QString& path) {
    const auto format = formatOfExtension(QFileInfo(path).suffix().toStdString());
    return format.value_or(FileFormat::Docx);
}

bool hasKnownEnding(const QString& path) {
    const QString ending = QFileInfo(path).suffix().toLower();
    return formatOfExtension(ending.toStdString()) || ending == QLatin1String("dotx") ||
           ending == QLatin1String("docm") || ending == QLatin1String("dotm");
}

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
    static const QStringList ends{QStringLiteral("docx"), QStringLiteral("dotx"),     QStringLiteral("docm"),
                                  QStringLiteral("dotm"), QStringLiteral("doc"),      QStringLiteral("txt"),
                                  QStringLiteral("md"),   QStringLiteral("markdown"), QStringLiteral("rtf")};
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
