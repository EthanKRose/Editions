#pragma once

#include <QObject>
#include <QStringList>

namespace de {

// Opens the files that the system hands to the app: from the command line, or on macOS from the Finder.
// Create it before the first window. For the thread of the user interface.
class SystemFiles : public QObject {
    Q_OBJECT

public:
    // Listens to the application, which must outlive it.
    explicit SystemFiles(QObject* parent = nullptr);

    // In the window that is active, or any, or a new one. Relative ones are looked for in the current folder.
    static void open(const QStringList& files);

    bool eventFilter(QObject* watched, QEvent* event) override;
};

} // namespace de
