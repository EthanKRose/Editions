#include "app/paper.h"

#include "app/document_session.h"
#include "app/message_bar.h"
#include "platform/page_painter.h"
#include "platform/printed_images.h"

#include <QEventLoop>
#include <QMessageBox>
#include <QPageLayout>
#include <QPageRanges>
#include <QPageSize>
#include <QPainter>
#include <QPrinter>
#include <QProgressDialog>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace de {

namespace {

QPageLayout paperOf(const PageLayout& page) {
    const double width = toPoints(page.width), height = toPoints(page.height);
    // By the nearest paper that has a name, since a printer knows those.
    const QPageSize size(QSizeF(std::min(width, height), std::max(width, height)), QPageSize::Point);
    QPageLayout result(size, width > height ? QPageLayout::Landscape : QPageLayout::Portrait, QMarginsF());
    result.setMode(QPageLayout::FullPageMode);
    return result;
}

bool isSamePaper(const QPageLayout& a, const QPageLayout& b) {
    const QSizeF difference = a.fullRect(QPageLayout::Point).size() - b.fullRect(QPageLayout::Point).size();
    return std::abs(difference.width()) < 3 && std::abs(difference.height()) < 3;
}

} // namespace

bool waitForPages(DocumentSession& session, QWidget* window) {
    LayoutController& layout = session.layout();
    const auto isReady = [&] {
        return layout.isSettled() && layout.state().document == session.editor().document();
    };
    if (isReady())
        return true;
    QProgressDialog progress(MessageBar::tr("The pages are being laid out…"), MessageBar::tr("Cancel"), 0, 0,
                             window);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(24 * 60 * 60 *
                                1000); // by our own timer, as that of Qt needs a number of steps
    QTimer::singleShot(std::chrono::milliseconds{300}, &progress, &QWidget::show);
    QEventLoop loop;
    bool hasFailed = false, isSecondTry = false;
    const auto tryAgain = [&] {
        isSecondTry = true;
        layout.showVersion(session.editor().document());
    };
    QObject::connect(&layout, &LayoutController::layoutChanged, &loop, [&] {
        if (isReady())
            loop.quit();
    });
    QObject::connect(&layout, &LayoutController::layoutFailed, &loop, [&] {
        if (!isSecondTry) {
            tryAgain();
            return;
        }
        hasFailed = true;
        loop.quit();
    });
    QObject::connect(&progress, &QProgressDialog::canceled, &loop, &QEventLoop::quit);
    if (layout.hasFailed() || layout.state().document != session.editor().document())
        tryAgain(); // else nothing would come
    if (!hasFailed && !isReady())
        loop.exec();
    progress.hide();
    if (hasFailed)
        QMessageBox::warning(
            window, MessageBar::tr("Editions"),
            MessageBar::tr("Not all pages can be laid out, so nothing was printed or written. "
                           "The text is safe."));
    return !hasFailed && isReady();
}

void prepare(QPrinter& printer, const LayoutState& layout, const QString& title) {
    printer.setDocName(title);
    printer.setPageLayout(paperOf(*layout.pages.front()));
}

Printing printPages(QPrinter& printer, const LayoutState& layout,
                    const std::function<bool(int done, int all)>& goOn) {
    const QPageRanges ranges = printer.pageRanges();
    std::vector<const PageLayout*> pages;
    for (std::size_t i = 0; i < layout.pages.size(); ++i)
        if (ranges.isEmpty() || ranges.contains(static_cast<int>(i) + 1))
            pages.push_back(layout.pages[i].get());
    if (pages.empty())
        return Printing::NoPages;

    // One that the user has chosen instead counts for all pages.
    const QPageLayout chosen = printer.pageLayout();
    const bool isOwn = isSamePaper(chosen, paperOf(*layout.pages.front()));
    const auto usePaperFor = [&](const PageLayout& page) {
        QPageLayout paper = paperOf(page);
        if (!isOwn)
            paper.setPageSize(chosen.pageSize());
        printer.setPageLayout(paper);
    };

    usePaperFor(*pages.front());
    QPainter painter;
    if (!painter.begin(&printer))
        return Printing::Failed;
    PagePainter drawing;
    PrintedImages images(painter, {});
    const int all = static_cast<int>(pages.size());
    for (int i = 0; i < all; ++i) {
        const PageLayout& page = *pages[static_cast<std::size_t>(i)];
        if (!goOn(i, all)) {
            printer.abort();
            return Printing::Stopped;
        }
        if (i > 0) {
            usePaperFor(page);
            if (!printer.newPage())
                return Printing::Failed;
        }
        const QSizeF paper = printer.pageLayout().fullRect(QPageLayout::Point).size();
        const double width = toPoints(page.width), height = toPoints(page.height);
        const double fit = isOwn ? 1.0 : std::min({1.0, paper.width() / width, paper.height() / height});
        painter.save();
        painter.scale(printer.logicalDpiX() / 72.0, printer.logicalDpiY() / 72.0);
        if (!isOwn)
            painter.translate((paper.width() - fit * width) / 2, (paper.height() - fit * height) / 2);
        painter.scale(fit, fit);
        PaintOptions options;
        options.images = &images;
        drawing.paint(painter, page, options);
        painter.restore();
    }
    return painter.end() && printer.printerState() != QPrinter::Error ? Printing::Done : Printing::Failed;
}

void printDocument(DocumentSession& session, const FileTools& tools, const QString& title, QWidget* window) {
    if (!waitForPages(session, window))
        return;
    const LayoutState layout = session.layout().state(); // other windows can go on meanwhile
    QPrinter printer(QPrinter::HighResolution);
    prepare(printer, layout, title);
    if (!tools.askForPrinter(printer, static_cast<int>(layout.pages.size()), window))
        return;

    QProgressDialog progress(window);
    progress.setWindowTitle(MessageBar::tr("Print"));
    progress.setCancelButtonText(MessageBar::tr("Cancel"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    const Printing end = printPages(printer, layout, [&progress](int done, int all) {
        progress.setMaximum(all);
        progress.setLabelText(MessageBar::tr("Page %1 of %2 is being printed.").arg(done + 1).arg(all));
        progress.setValue(done); // which looks for clicks
        return !progress.wasCanceled();
    });
    progress.reset();
    if (end == Printing::Failed)
        QMessageBox::warning(window, MessageBar::tr("Print"),
                             MessageBar::tr("The printer did not take the pages. The document is as it was. "
                                            "Look at the printer, then print again."));
    else if (end == Printing::NoPages)
        QMessageBox::information(
            window, MessageBar::tr("Print"),
            MessageBar::tr("Nothing was printed. The last page of the document is %1. Choose others.")
                .arg(layout.pages.size()));
}

} // namespace de
