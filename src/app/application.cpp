#include "app/application.h"

#include "app/main_window.h"
#include "app/system_files.h"
#include "platform/image_decoder.h"
#include "platform/page_painter.h"
#include "platform/shaping_locale.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QtEnvironmentVariables>

namespace de {

namespace {

// What a crash during a save has left in our folder. Another running app may be writing newer ones.
void removeOldFiles(const QString& folder) {
    const QDateTime yesterday = QDateTime::currentDateTimeUtc().addDays(-1);
    for (const QFileInfo& each : QDir(folder).entryInfoList({QStringLiteral("writing-*")}, QDir::Files))
        if (each.lastModified() < yesterday)
            QFile::remove(each.filePath());
}

} // namespace

int runEditions(int argc, char** argv, const std::function<FileTools()>& makeTools) {
#ifdef Q_OS_MACOS
    if (!qEnvironmentVariableIsSet(largestGlyphImage))
        qputenv(largestGlyphImage, "256"); // more would let Qt keep very large images
#endif
    qputenv(noImageThreads, "1");
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Editions")); // of our folder, on all systems
    useSameShapingEverywhere();
    const FileTools tools = makeTools ? makeTools() : FileTools();
    removeOldFiles(tools.ownFolder);
    const SystemFiles files;
    // Deletes itself, as the ones that it opens do.
    const QPointer<MainWindow> window = new MainWindow(newDocument(), {}, tools);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->show();
    window->offerRecovery(); // before the files: one of them may be among those
    SystemFiles::open(QApplication::arguments().mid(1));
    return QApplication::exec();
}

} // namespace de
