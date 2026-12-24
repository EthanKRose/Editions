#include "app/header_bar.h"

#include "app/action_registry.h"
#include "app/page_canvas.h"

#include <QAction>
#include <QLabel>
#include <QShortcut>

namespace de {

HeaderBar::HeaderBar(ActionRegistry& actions, PageCanvas& canvas, QWidget* parent)
    : QToolBar(tr("Header and footer"), parent), canvas_(canvas), name_(new QLabel(this)) {
    setAccessibleName(tr("Header and footer"));
    setMovable(false);
    setToolButtonStyle(Qt::ToolButtonTextOnly);
    setContextMenuPolicy(Qt::PreventContextMenu);
    name_->setObjectName("part");
    name_->setContentsMargins(8, 0, 8, 0);
    addWidget(name_);
    for (const char* id : {"editHeader", "editFooter", "leaveHeader", "", "differentFirstPage",
                           "differentEvenPages", "sameAsBefore", "", "pageNumber", "pageCount"}) {
        if (*id == 0) {
            addSeparator();
            continue;
        }
        QAction* action = actions.action(id);
        addAction(action);
        widgetForAction(action)->setFocusPolicy(Qt::TabFocus);
    }
    connect(this, &QToolBar::actionTriggered, &canvas, [&canvas] { canvas.setFocus(); });
    auto* escape = new QShortcut(Qt::Key_Escape, this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, &canvas, [&canvas] {
        canvas.leaveHeader();
        canvas.setFocus();
    });
    connect(&canvas, &PageCanvas::viewChanged, this, &HeaderBar::refresh);
    hide();
}

void HeaderBar::refresh() {
    name_->setText(canvas_.editedName());
    if (isVisibleTo(parentWidget()) != canvas_.edited().has_value())
        setVisible(canvas_.edited().has_value());
}

} // namespace de
