#pragma once

#include "app/document_session.h"
#include "layout/layout_state.h"
#include "platform/page_painter.h"

#include <QAbstractScrollArea>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QTimer>

#include <cstddef>
#include <map>
#include <optional>
#include <vector>

class QPainter;

namespace de {

// Shows the pages of a document below one another, and scrolls and zooms them (docs/SPEC.md 10).
//
// All places are in the viewport, in its logical pixels. Zoom only scales what is painted: at 100%, an inch
// is 96 logical pixels, and pages begin at whole device pixels, so that text is sharp.
class PageCanvas : public QAbstractScrollArea {
    Q_OBJECT

public:
    static constexpr double minZoom = 0.25, maxZoom = 4;

    // The session must outlive the canvas.
    explicit PageCanvas(DocumentSession& session, QWidget* parent = nullptr);

    double zoom() const { return zoom_; }
    // The place that `fixed` is over stays there, as far as the scroll bars can go.
    void setZoom(double zoom, QPointF fixed);
    void setZoom(double zoom); // around the middle of the view
    void zoomIn();             // to the next step
    void zoomOut();

    std::size_t
    currentPage() const; // the first one of which the middle is visible, or else the one in the middle
    QRectF pageRect(std::size_t page) const;
    std::vector<std::size_t> cachedPages() const; // those with a picture in memory

Q_SIGNALS:
    // The zoom, the pages or the part of them that is shown may be others.
    void viewChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent* event) override;
    bool viewportEvent(QEvent* event) override;

private:
    // How a page was last shown. A page whose picture would be too large has none, and is drawn each time.
    struct Picture {
        Ref<PageLayout> page;
        double scale = 0; // device pixels for a point
        QPixmap pixmap;
    };
    struct Place { // on a page or beside it
        std::size_t page = 0;
        Point point;
    };
    struct PageRange { // up to but not including `last`
        std::size_t first = 0, last = 0;
    };

    double scale() const { return zoom_ * 96 / 72; } // logical pixels for a point
    double snapped(double length) const;             // to whole device pixels
    PageRange visiblePages() const;
    Place placeAt(QPointF at) const; // there must be a page
    QRectF toViewport(std::size_t page, const Rect& rect) const;

    bool arrange(); // the pages and the scroll bars; false if all pages are where they were
    void viewMoved();
    void showLayout(std::size_t first, std::size_t last); // these pages are new
    std::optional<Rect> refresh(std::size_t page);        // the picture; returns what changed on the page
    void drawPage(QPainter& painter, const PageLayout& page, const QRectF& area);

    DocumentSession& session_;
    PagePainter painter_;
    double zoom_ = 1;
    std::vector<QRectF> places_; // of the pages, from the top of the document and the middle of its width
    std::map<std::size_t, Picture> pictures_;
    QTimer neighbours_; // draws the pages beside the visible ones when there is time
    QTimer gesture_;    // runs while the user zooms: pictures are scaled, and drawn again when it ends
};

} // namespace de
