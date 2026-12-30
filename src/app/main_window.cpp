#include "app/main_window.h"

#include "app/action_registry.h"
#include "app/autosave.h"
#include "app/file_opener.h"
#include "app/file_saver.h"
#include "app/find_bar.h"
#include "app/format_toolbar.h"
#include "app/header_bar.h"
#include "app/message_bar.h"
#include "app/page_canvas.h"

#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QVBoxLayout>
#include <QWidget>

#include <utility>

namespace de {

MainWindow::MainWindow(Document document, LayoutTools tools, FileTools files)
    : layoutTools_(std::move(tools)), fileTools_(std::move(files)),
      session_(std::move(document), layoutTools_), canvas_(new PageCanvas(session_, this)),
      actions_(new ActionRegistry(session_, *canvas_, fileTools_.canSave(), this)),
      toolbar_(new FormatToolbar(*actions_, session_, *canvas_, this)),
      headerBar_(new HeaderBar(*actions_, *canvas_, this)), findBar_(new FindBar(session_, *canvas_, this)),
      opener_(new FileOpener(fileTools_, this)), saver_(new FileSaver(session_, fileTools_, this)),
      autosave_(new Autosave(session_, fileTools_)), work_(new MessageBar(tr("Work on files"), this)),
      notice_(new MessageBar(tr("About this file"), this)),
      warning_(new MessageBar(tr("Copy for recovery"), this)), page_(new QLabel(this)),
      zoom_(new QLabel(this)) {
    setAcceptDrops(true);
    resize(1024, 768);
    auto* content = new QWidget(this);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins({});
    layout->setSpacing(0);
    layout->addWidget(work_);
    layout->addWidget(warning_);
    layout->addWidget(notice_);
    layout->addWidget(canvas_, 1);
    layout->addWidget(headerBar_);
    layout->addWidget(findBar_); // below, so that the text stays where it is when the bar opens
    setCentralWidget(content);
    addToolBar(toolbar_);
    connect(actions_, &ActionRegistry::toolbarWanted, toolbar_, &FormatToolbar::takeFocus);
    connect(actions_, &ActionRegistry::findBarWanted, findBar_, &FindBar::open);
    connect(actions_, &ActionRegistry::matchWanted, findBar_, &FindBar::go);
    connect(canvas_, &PageCanvas::escapePressed, findBar_, &FindBar::dismiss);
    connectFiles();
    canvas_->setFocus();

    QMenu* menu = nullptr;
    for (const ActionRegistry::Entry& entry : actions_->entries()) {
        if (!menu || menu->title() != entry.menu)
            menu = menuBar()->addMenu(entry.menu);
        else if (entry.startsGroup)
            menu->addSeparator();
        menu->addAction(entry.action);
        if (entry.whyNot) // shows as a tip why it is grey
            menu->setToolTipsVisible(true);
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
    autosave_->retire();
    delete saver_;
    delete opener_;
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
    showTitle();
}

} // namespace de
