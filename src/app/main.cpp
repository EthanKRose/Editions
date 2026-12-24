#include "app/main_window.h"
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
    de::useSameShapingEverywhere();
    de::MainWindow window;
    window.show();
    return app.exec();
}
