#pragma once

#include <QMainWindow>

namespace de {

// The window of one document. Owns its menus and actions through Qt's parent-child system.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
};

} // namespace de
