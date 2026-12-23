#pragma once

#include "app/document_session.h"
#include "core/edit/editor.h"
#include "layout/geometry.h"
#include "layout/layout_state.h"
#include "platform/page_painter.h"

#include <QAbstractScrollArea>
#include <QPixmap>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QString>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

class QPainter;

namespace de {

// Shows the pages of a document below one another with the caret and the selection, scrolls and zooms them,
// and turns keys and the mouse into commands (docs/SPEC.md 10). The caret of the document is the head of the
// editor's selection; what the document does not know of it, the canvas keeps: on which side of a line's end
// it is, and which horizontal place the up and down keys hold on to.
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
    std::size_t pictureBytes() const;             // what these pictures take

    // Changes the document, as one undo step or as a part of the typing before, and shows the caret, which
    // then stands beside that character. If that is refused, it says so in message().
    using Command = std::function<Transaction(const EditContext&)>;
    void run(const Command& command, Affinity caret = Affinity::After);
    void undo();
    void redo();
    void selectAll(); // without scrolling
    Caret caret() const { return {session_.editor().selection().head, affinity_}; }

Q_SIGNALS:
    // The document, the selection, the zoom, the pages or the part of them that is shown may be others.
    void viewChanged();
    // For the user: why nothing happened. Empty when the next command has worked.
    void message(const QString& text);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool focusNextPrevChild(bool next) override; // no: Tab is text here

private:
    // How a page was last shown. If the picture would be too large, it has only the part that was visible.
    struct Picture {
        Ref<PageLayout> page;
        double scale = 0; // device pixels for a point
        QRect part;       // what the picture has, in device pixels from the corner of the page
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
    void drawSelection(QPainter& painter, std::size_t page);
    void drawPage(QPainter& painter, const PageLayout& page, const QRectF& area);

    QRect caretArea() const;          // empty if it is nowhere
    void measure();                   // where the caret and the selection are
    void showCaret(bool isScrolling); // after a change of the document or the selection
    void restartBlinking();

    // What is selected at once: with the mouse, by one, two or three clicks.
    enum class Unit : std::uint8_t { Character, Word, Paragraph };
    void select(Position anchor, Caret head, bool isScrolling = true);
    void move(Move move, bool isSelecting);
    void movePage(bool isDown, bool isSelecting);
    void travel(bool isUndo);
    std::optional<Caret> caretAt(QPointF at); // on the newest pages; lays them out if they are missing
    std::pair<Position, Position> unitAt(const Caret& caret) const;
    void press(QPointF at, Unit unit);
    void drag(QPointF to);
    void scrollWhileDragging();

    DocumentSession& session_;
    Affinity affinity_ = Affinity::After;
    std::optional<Emu> wantedX_; // while up and down follow one another
    std::optional<PageRect> caretRect_;
    std::vector<PageRect> selected_;
    bool isCaretOn_ = true;
    QTimer blink_;

    Unit unit_ = Unit::Character;
    std::optional<std::pair<Position, Position>> dragged_; // what was selected when the button went down
    QPointF pointer_;                                      // while dragging
    QTimer dragScroll_;                                    // while the pointer is outside
    QPointF doubleClickedAt_;
    std::optional<std::uint64_t> doubleClickTime_; // of the event, in ms

    PagePainter painter_;
    double zoom_ = 1;
    std::vector<QRectF> places_; // of the pages, from the top of the document and the middle of its width
    std::map<std::size_t, Picture> pictures_;
    QTimer neighbours_; // draws the pages beside the visible ones when there is time
    QTimer gesture_;    // runs while the user zooms: pictures are scaled, and drawn again when it ends
};

} // namespace de
