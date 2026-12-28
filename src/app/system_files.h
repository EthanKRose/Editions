#pragma once

#include <QObject>
#include <QStringList>

namespace de {

// What the system wants from the app as a whole. Opens the files that it hands over: from the command line,
// or on macOS from the Finder. Lets no Quit pass before all windows have agreed. Create it before the first
// window. For the thread of the user interface.
class SystemFiles : public QObject {
    Q_OBJECT

public:
    // Listens to the application, which must outlive it.
    explicit SystemFiles(QObject* parent = nullptr);

    // In the window that is active, or any, or a new one. Relative ones are looked for in the current folder.
    static void open(const QStringList& files);

    // Between the two, files wait. So a document that is being recovered has its file before the system can
    // open that in another window.
    void hold() { isHolding_ = true; }
    void release();

    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool isHolding_ = false;
    QStringList held_;
};

} // namespace de
