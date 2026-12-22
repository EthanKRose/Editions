#include "app/main_window.h"

#include <QAction>
#include <QApplication>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>

namespace de {

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(tr("Editions"));
    resize(1024, 768);

    QMenu* file = menuBar()->addMenu(tr("&File"));
    QAction* quit = file->addAction(tr("&Quit"));
    quit->setMenuRole(QAction::QuitRole);
    auto keys = QKeySequence::keyBindings(QKeySequence::Quit);
    if (keys.isEmpty()) // Windows has no standard Quit key
        keys = {QKeySequence(Qt::CTRL | Qt::Key_Q)};
    quit->setShortcuts(keys);
    // Asks every window to close first; one that refuses keeps the app open. Queued, so that no window
    // closes inside its own menu's event handler.
    connect(quit, &QAction::triggered, qApp, &QApplication::quit, Qt::QueuedConnection);
}

} // namespace de
