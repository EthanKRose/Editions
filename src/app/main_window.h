#pragma once

#include "app/document_session.h"

#include <QMainWindow>

class QLabel;

namespace de {

class ActionRegistry;
class FindBar;
class HeaderBar;
class FormatToolbar;
class PageCanvas;

// The window of one document, which it owns. Its widgets and actions belong to it through Qt's parent-child
// system.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    // Tests bring their own document and tools.
    explicit MainWindow(Document document = newDocument(), LayoutTools tools = {});
    ~MainWindow() override;
    MainWindow(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

    DocumentSession& session() { return session_; }
    PageCanvas& canvas() { return *canvas_; }
    FormatToolbar& toolbar() { return *toolbar_; }
    HeaderBar& headerBar() { return *headerBar_; }
    FindBar& findBar() { return *findBar_; }
    const ActionRegistry& registry() const { return *actions_; }

private:
    void showView(); // in the status bar, and what can be done now

    DocumentSession session_;
    PageCanvas* canvas_ = nullptr;
    ActionRegistry* actions_ = nullptr;
    FormatToolbar* toolbar_ = nullptr;
    HeaderBar* headerBar_ = nullptr;
    FindBar* findBar_ = nullptr;
    QLabel* page_ = nullptr;
    QLabel* zoom_ = nullptr;
};

} // namespace de
