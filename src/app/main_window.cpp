#include "app/main_window.h"

#include <QAction>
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
    // close(), not QApplication::quit(), so that a later close prompt can refuse.
    connect(quit, &QAction::triggered, this, &QWidget::close);
}

} // namespace de
