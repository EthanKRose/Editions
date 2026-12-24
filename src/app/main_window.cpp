#include "app/main_window.h"

#include "app/action_registry.h"
#include "app/find_bar.h"
#include "app/format_toolbar.h"
#include "app/header_bar.h"
#include "app/page_canvas.h"

#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QVBoxLayout>
#include <QWidget>

#include <utility>

namespace de {

MainWindow::MainWindow(Document document, LayoutTools tools)
    : session_(std::move(document), std::move(tools)), canvas_(new PageCanvas(session_, this)),
      actions_(new ActionRegistry(session_, *canvas_, this)),
      toolbar_(new FormatToolbar(*actions_, session_, *canvas_, this)),
      headerBar_(new HeaderBar(*actions_, *canvas_, this)), findBar_(new FindBar(session_, *canvas_, this)),
      page_(new QLabel(this)), zoom_(new QLabel(this)) {
    setWindowTitle(tr("Editions (preview: cannot save)"));
    resize(1024, 768);
    auto* content = new QWidget(this);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    layout->addWidget(canvas_, 1);
    layout->addWidget(headerBar_);
    layout->addWidget(findBar_); // below, so that the text stays where it is when the bar opens
    setCentralWidget(content);
    addToolBar(toolbar_);
    connect(actions_, &ActionRegistry::toolbarWanted, toolbar_, &FormatToolbar::takeFocus);
    connect(actions_, &ActionRegistry::findBarWanted, findBar_, &FindBar::open);
    connect(actions_, &ActionRegistry::matchWanted, findBar_, &FindBar::go);
    connect(canvas_, &PageCanvas::escapePressed, findBar_, &FindBar::dismiss);
    canvas_->setFocus();

    QMenu* menu = nullptr;
    for (const ActionRegistry::Entry& entry : actions_->entries()) {
        if (!menu || menu->title() != entry.menu)
            menu = menuBar()->addMenu(entry.menu);
        else if (entry.startsGroup)
            menu->addSeparator();
        menu->addAction(entry.action);
    }

    statusBar()->addPermanentWidget(page_);
    statusBar()->addPermanentWidget(zoom_);
    connect(canvas_, &PageCanvas::viewChanged, this, &MainWindow::showView);
    const QString failure = tr("Not all pages can be shown. The text is safe.");
    const auto say = [this, failure](const QString& text) {
        if (!text.isEmpty() || statusBar()->currentMessage() != failure) // that stays until it is over
            statusBar()->showMessage(text);
    };
    connect(canvas_, &PageCanvas::message, statusBar(), say);
    connect(toolbar_, &FormatToolbar::message, statusBar(), say);
    connect(&session_.layout(), &LayoutController::layoutFailed, this,
            [this, failure] { statusBar()->showMessage(failure); });
    connect(&session_.layout(), &LayoutController::layoutChanged, this, [this, failure] {
        if (session_.layout().state().isComplete() && statusBar()->currentMessage() == failure)
            statusBar()->clearMessage();
    });
    showView();
}

// What shows the session goes before it.
MainWindow::~MainWindow() {
    delete findBar_;
    delete headerBar_;
    delete toolbar_;
    delete actions_;
    delete canvas_;
}

void MainWindow::showView() {
    page_->setText(tr("Page %1 of %2").arg(canvas_->currentPage() + 1).arg(session_.layout().pages().size()));
    zoom_->setText(tr("%1%").arg(qRound(canvas_->zoom() * 100)));
    actions_->refresh();
}

} // namespace de
