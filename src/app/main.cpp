#include "app/main_window.h"
#include "app/system_files.h"
#include "platform/image_decoder.h"
#include "platform/page_painter.h"
#include "platform/shaping_locale.h"

#include <QApplication>
#include <QtEnvironmentVariables>

int main(int argc, char* argv[]) {
#ifdef Q_OS_MACOS
    if (!qEnvironmentVariableIsSet(de::largestGlyphImage))
        qputenv(de::largestGlyphImage, "256"); // more would let Qt keep very large images
#endif
    qputenv(de::noImageThreads, "1");
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Editions")); // of our folder, on all systems
    de::useSameShapingEverywhere();
    const de::SystemFiles files;
    auto* window = new de::MainWindow; // deletes itself, as the ones that it opens do
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->show();
    de::SystemFiles::open(QApplication::arguments().mid(1));
    return QApplication::exec();
}
