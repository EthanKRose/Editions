#include "app/system_files.h"

#include "app/main_window.h"

#include <QApplication>
#include <QFileOpenEvent>

#include <utility>

namespace de {

SystemFiles::SystemFiles(QObject* parent) : QObject(parent) { qApp->installEventFilter(this); }

void SystemFiles::open(const QStringList& files) {
    if (files.isEmpty())
        return;
    auto* window = qobject_cast<MainWindow*>(QApplication::activeWindow());
    if (!window && !MainWindow::all().isEmpty())
        window = MainWindow::all().constFirst();
    if (!window) {
        window = new MainWindow; // deletes itself
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
    }
    for (const QString& path : files)
        window->open(path, true);
}

bool SystemFiles::eventFilter(QObject* watched, QEvent* event) {
    if (watched == qApp && event->type() == QEvent::Quit && !MainWindow::canQuit()) {
        event->ignore();
        return true;
    }
    if (watched != qApp || event->type() != QEvent::FileOpen)
        return QObject::eventFilter(watched, event);
    const QString path = static_cast<const QFileOpenEvent*>(event)->file();
    if (isHolding_ && !path.isEmpty())
        held_ += path;
    else if (!path.isEmpty())
        open({path});
    return true;
}

void SystemFiles::release() {
    isHolding_ = false;
    open(std::exchange(held_, {}));
}

} // namespace de
