#include "app/main_window.h"
#include "platform/shaping_locale.h"

#include <QApplication>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    de::useSameShapingEverywhere();
    de::MainWindow window;
    window.show();
    return app.exec();
}
