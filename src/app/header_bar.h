#pragma once

#include <QToolBar>

class QLabel;

namespace de {

class ActionRegistry;
class PageCanvas;

// Below the pages while a header or footer is edited: which one that is, and what can be done with it. The
// actions are those of the menu Page.
class HeaderBar : public QToolBar {
    Q_OBJECT

public:
    // Both must outlive the bar.
    HeaderBar(ActionRegistry& actions, PageCanvas& canvas, QWidget* parent = nullptr);

private:
    void refresh();

    PageCanvas& canvas_;
    QLabel* name_;
};

} // namespace de
