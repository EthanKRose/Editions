#pragma once

#include "app/document_session.h"
#include "app/image_frame.h"
#include "app/new_images.h"
#include "core/base/result.h"
#include "core/commands/format_copy.h"
#include "core/commands/images.h"
#include "core/commands/text.h"
#include "core/edit/editor.h"
#include "io/base/loss_report.h"
#include "layout/geometry.h"
#include "layout/layout_state.h"
#include "platform/background_job.h"
#include "platform/image_store.h"
#include "platform/page_painter.h"
#include "platform/placed_images.h"

#include <QAbstractScrollArea>
#include <QClipboard>
#include <QColor>
#include <QPixmap>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariant>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <utility>
#include <vector>

class QKeyEvent;
class QPainter;

namespace de {

struct FoundText;
struct ImageRoom;
struct Slice;
struct TextMatch;

// Text of an input method that is not in the document yet: the pages show a copy of the document with it.
struct Composition {
    QString text;
    std::optional<TextRange> replaced; // what it takes the place of; empty: the selection
    Position start;                    // of the text in the copy
    std::uint32_t caret = 0;           // from there
    bool isCaretShown = true;
    struct Marked { // a part that the input method points out
        int from = 0, length = 0;
        QColor color;
    };
    std::vector<Marked> marked;
};

// A part of a page; for one that is edited, the header or footer there.
struct EditedPart {
    std::size_t page = 0;
    PageArea area;
    bool operator==(const EditedPart&) const = default;
};

// Whether the text of a key press is meant to be typed.
bool isTyped(const QKeyEvent& event);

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
    using Command = std::function<Result<Transaction>(const EditContext&)>;
    // Returns false if it is refused. `isShown`: scroll to the caret if need be.
    bool run(const Command& command, Affinity caret = Affinity::After, bool isShown = true);
    void undo();
    void redo();
    void selectAll(); // without scrolling
    // With the clipboard of the system. What a paste has to leave out is in message().
    void cut();
    bool copy();  // false if nothing is selected, or if that did not work
    void paste(); // with the formatting, if this app has copied it or another one offers RTF
    void pastePlain(QClipboard::Mode from = QClipboard::Clipboard);
    // The pictures in these files, one behind the other in the place of the selection, as one undo step.
    // What is no picture is in message(), and does not keep the others out.
    void insertImages(const QStringList& files);
    bool isInserting() const { return !arrivals_.empty(); } // pictures that are still being read or packed
    // Does something that can open a dialog. Pictures that are ready meanwhile go in, in their order, once it
    // is over: the dialog is for the text that is selected now.
    void holdPictures(const std::function<void()>& action);
    // Takes the formatting at the selection along, like with a brush. What the mouse selects next gets it:
    // once, or if it lasts, until Escape. Or puts the brush away if it does not last and is in the hand.
    void pickFormat(bool isLasting);
    bool isPainting() const { return brush_ != Brush::None; }
    void paintFormat(); // gives the selection the formatting that was picked last, if any
    bool hasFormat() const { return picked_.has_value(); }
    // Marks these on the visible pages, as far as their paragraphs are still the same; null marks nothing.
    void setMatches(std::shared_ptr<const FoundText> matches);
    std::size_t markedCount();                // how many places are marked there
    bool selectMatch(const TextMatch& match); // and shows it; false if it is on no page
    void typeTab(bool isBack);                // or what else the key means at this place
    // What the selection touches of a table: its whole rows or columns, or all of the table.
    enum class TablePart : std::uint8_t { Rows, Columns, Table };
    void selectInTable(TablePart part);
    // How wide the columns are that this table has on the page with the caret, or else on any. Those of its
    // grid if it is not laid out.
    std::vector<Emu> columnWidths(const Table& table);
    // The header or footer with the caret, and the page on which the user edits it.
    const std::optional<EditedPart>& edited() const { return edited_; }
    QString editedName() const; // for the user, such as "Header, section 1"; empty for the body
    // Goes to that of the page with the caret, or of the current one. If it has none, it gets one.
    void editHeader(RegionKind kind);
    void leaveHeader(); // to where the caret was in the body
    // From a footnote to behind its reference. False if the caret is in none.
    bool leaveNote();
    // Changes which headers or footers there are, and goes to the one that the page shows then. That is one
    // undo step, also if it has to be made. Only while one is edited.
    void changeHeaders(const Command& command);
    Caret caret() const { return {session_.editor().selection().head, affinity_}; }
    // Where the selected picture is now, as wrapImage() takes it, so that it stays there when it leaves its
    // line. None if no picture is selected. Lays out the page with it if that is missing.
    std::optional<ImagePlace> pictureOffset();
    // Whether an input method has text that is not in the document yet.
    bool isComposing() const { return composition_.has_value(); }
    void endComposition(); // its text goes into the document
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

Q_SIGNALS:
    // The document, the selection, the zoom, the pages or the part of them that is shown may be others.
    void viewChanged();
    // For the user: why nothing happened. Empty when the next command has worked.
    void message(const QString& text);
    // Files that are no pictures were dropped here.
    void documentsDropped(const QStringList& files);
    void escapePressed();              // with nothing in the canvas to end by it
    void contextMenuWanted(QPoint at); // on the screen
    // A double click on a picture, which is selected.
    void pictureActivated();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool focusNextPrevChild(bool next) override; // no: Tab is text here

private:
    // How a page was last shown. If the picture would be too large, it has only the part that was visible.
    struct Picture {
        Ref<PageLayout> page;
        double scale = 0; // device pixels for a point
        QRect part;       // what the picture has, in device pixels from the corner of the page
        QPixmap pixmap;
        bool isOld = false; // something came for it that is not in it
    };
    struct Place { // on a page or beside it
        std::size_t page = 0;
        Point point;
    };
    struct Held { // a place that a zoom gesture keeps where it is in the viewport
        QPointF at;
        Place place;
        QPoint scrolled; // what the scroll bars had then
    };
    struct PageRange { // up to but not including `last`
        std::size_t first = 0, last = 0;
    };

    double scale() const { return zoom_ * 96 / 72; }    // logical pixels for a point
    QPointF exactCorner(std::size_t page) const;        // of pageRect(), not yet on a whole pixel
    double snapped(double length) const;                // to whole device pixels
    QPointF onPage(std::size_t page, QPointF at) const; // in points from its corner, also beside it
    PageRange visiblePages() const;
    Place placeAt(QPointF at) const; // there must be a page
    QPoint scrolled() const;         // the values of the scroll bars
    QRectF toViewport(std::size_t page, const Rect& rect) const;

    bool arrange(); // the pages and the scroll bars; false if all pages are where they were
    void viewMoved();
    void showLayout(std::size_t first, std::size_t last); // these pages are new
    // The picture; returns what changed on the page. `isAhead`: nobody sees it yet.
    std::optional<Rect> refresh(std::size_t page, bool isAhead = false);
    // The picture begins at `from`. That and the area are in device pixels from the corner of the page.
    void draw(QPixmap& pixmap, QPoint from, const PageLayout& page, const QRect& area);
    // Whether the picture of the page is mostly dark there, in the viewport. Looks at a few pixels only.
    bool isDark(std::size_t page, const QRectF& area) const;
    void shade(QPainter& painter, std::size_t page, const std::vector<PageRect>& rects, const QColor& color);
    void drawPage(QPainter& painter, const PageLayout& page, const QRect& area);
    void showImage(const Blob& blob); // it is ready

    // In page_canvas_matches.cpp.
    struct Marks {
        Ref<PageLayout> page;
        std::vector<PageRect> rects;
    };
    const std::vector<PageRect>& marksOn(std::size_t index); // valid until the next call
    void drawMatches(QPainter& painter, std::size_t page);

    QRect caretArea() const; // empty if it is nowhere
    void updateCaret();      // draws it again soon
    void drawCaret(QPainter& painter);
    void measure(); // where the caret and the visible part of the selection are
    // After a change of the document or the selection. Lays out up to the caret, but if there is a selection
    // and the view stays, that can be far from what is seen.
    void showCaret(bool isScrolling);
    void scrollTo(const QRect& area); // in the viewport, no farther than needed
    // The start of the selection if nothing of it is in the view, or the caret.
    void showSelection();
    // On these pages, also those that are of the version before.
    std::vector<PageRect> selectedRects(std::size_t first, std::size_t last) const;
    bool hasSelection() const; // that is not empty
    bool isOnSelection(QPointF at);
    void restartBlinking();
    Caret shownCaret() const; // that of the document, of the composed text or of a file that is dragged

    // Headers and footers, in page_canvas_headers.cpp. Which one is edited follows from the selection.
    bool isHere(const PageArea& area) const; // where the caret is, so that a click goes there
    bool isHere(std::size_t page, RegionKind kind) const;
    std::size_t nearPage() const { return edited_ ? edited_->page : 0; } // for Geometry
    void followSelection();
    bool editShown(const Command& command, std::size_t page, RegionKind kind);
    void editHeader(RegionKind kind, std::size_t page, const std::optional<Point>& at);
    std::optional<EditedPart> areaUnder(QPointF at);
    void tellCutCaret(); // in message(), if the caret is in a part of a header that the page does not show
    void drawHeaderState(QPainter& painter, std::size_t page, const PageLayout& layout);

    // Input methods, in page_canvas_ime.cpp. A composition ends before anything else happens to the document,
    // the selection or the focus. Then its text is committed.
    void compose(const QInputMethodEvent& event, std::optional<TextRange> replaced);
    void commit(const QString& text, std::optional<TextRange> replaced);
    void dropComposition(); // and show the document
    void resetInputMethod();
    TextRange rangeOf(const QInputMethodEvent& event) const; // that it replaces
    void selectAround(std::int64_t start, std::int64_t length);
    void drawComposition(QPainter& painter, std::size_t page);

    // New pictures, in page_canvas_images.cpp.
    using LoadImages = std::function<NewImages(const std::stop_token&)>; // on the thread
    struct Arrival { // pictures that are being read or packed
        LoadImages load;
        Selection place;     // that they take
        Selection selection; // what the user had then: if that is so still, the caret goes along
    };
    ImageRoom roomAt(const Position& position);
    // Returns the place behind them. The caret goes there too, or stays.
    Selection insertAt(const Selection& place, const std::vector<Image>& images, bool withCaret);
    void expect(LoadImages load, const Selection& place);
    void loadNext();
    void insertReady();
    void insertArrival(NewImages loaded);
    void moveArrivals(const Change& change);
    void refuse(const QStringList& names, bool hasOthers); // says so; there may be others that were inserted
    bool pastePicture();                                   // false if there is none on the clipboard
    bool pasteRtf();                                       // likewise
    // False if nothing was changed. `read` is what was lost before.
    bool paste(const Slice& slice, const LossReport& read = {});
    void showDropCaret(const std::optional<Caret>& caret);

    // A picture as an object, in page_canvas_objects.cpp.
    struct Resizing { // while a handle is dragged; the document waits until it is let go
        FrameHandle handle;
        QPointF from;  // on the page, in points: the view can move meanwhile
        QPointF moved; // the same
        PageRect picture;
    };
    // On the pages that are laid out. `isThroughText`: also one behind the text where letters are over it.
    std::optional<Position> pictureAt(QPointF at, bool isThroughText = false) const;

    // Moving a picture beside, before or behind the text, in page_canvas_moves.cpp.
    struct OnPage {
        std::size_t page = 0;
        PlacedImage picture;
    };
    struct Moving { // while it is dragged; the document waits until it is let go
        OnPage on;
        QPointF from;           // where the button went down, in the viewport
        QPointF grabbed;        // from the corner of the picture, in points
        bool isDragged = false; // or else it is a click so far
    };
    struct Nudged { // by the arrow keys: what that left, so that the next press can tell
        StateId state;
        Position at;
    };
    std::optional<OnPage> selectedFloat(); // lays out the page with it if that is missing
    void startMoving(QPointF at);
    void moveTo(QPointF at);
    Point draggedCorner(std::size_t page) const;
    void finishMoving(QPointF at);
    void place(const OnPage& source, Point corner);
    // Where the picture at this place is drawn, on that page or one beside it, after what the command does.
    // Lays out a copy, as the preview of an input method does, and then the document again.
    std::optional<std::pair<std::size_t, Point>> cornerAfter(const Command& command, Position at,
                                                             std::size_t page);
    // The layout with the offsets corrected until the picture is drawn at the corner of that page. `make`
    // gives the command for a layout. Empty if it does not come to that page.
    std::optional<FloatLayout> aimed(const std::function<Command(const FloatLayout&)>& make,
                                     FloatLayout layout, Position at, std::size_t page, Point corner);
    void sayCannotMove();
    bool moveToPage(std::size_t target);
    bool nudge(int key, bool isFar);
    bool leaveFloat();
    bool selectPictureAt(QPointF at, bool isThroughText = false); // false if there is none
    std::optional<PageRect> findSelectedPicture() const;
    std::optional<FrameHandle> handleUnder(QPointF at) const;
    void showPointer(QPointF at);
    bool startResizing(QPointF at); // false if there is no handle
    void resizeTo(QPointF at);
    QSizeF newSize(const PageRect& picture, const Resizing& pull) const; // in points
    void finishResizing();
    void drawPictureFrame(QPainter& painter);

    void addRow();
    void insertTab(); // the character

    // Tables, in page_canvas_tables.cpp.
    struct CellBeside { // that the pointer is left of or above, close to it and in no cell
        CellBox cell;
        TablePart part = TablePart::Rows;
    };
    struct ColumnBorder { // on a page
        std::size_t page = 0;
        Ref<Table> table;
        std::uint32_t inColumn = 0; // of the page, as for a CellBox
        std::size_t index = 0;      // from 1: that at the end of so many columns
        bool isRightToLeft = false;
        Emu x = 0;
    };
    struct Pulling { // at the border of a column; the document waits until it is let go
        ColumnBorder border;
        QPointF from;            // in the viewport, where the button went down
        double start = 0;        // the same across the page, in points: the view can move meanwhile
        bool isDragged = false;  // or else it is a click so far
        Emu moved = 0;           // in the direction of the table
        std::vector<Emu> widths; // of all columns as they are
        Emu least = 0, most = 0; // of `moved`
    };
    struct BesideDrag { // from the row or column that the button went down beside, to that at the pointer
        BlockId table;
        TablePart part = TablePart::Rows;
        std::size_t first = 0, end = 0;
    };
    std::optional<CellBeside> cellBesidePointer(QPointF at) const;
    // False if there is no table. `isExtending`: from the row or column where the selection begins, if that
    // is in the same table.
    bool selectBesidePointer(QPointF at, bool isExtending = false);
    bool dragBeside(QPointF to); // selects from beside_ to there; false if nothing is there
    std::optional<ColumnBorder> columnBorderAt(QPointF at) const;
    bool startPulling(QPointF at); // false if there is no border
    void pullTo(QPointF at);
    void finishPulling();
    void drawPulling(QPainter& painter);

    // What is selected at once: with the mouse, by one, two or three clicks.
    enum class Unit : std::uint8_t { Character, Word, Paragraph };
    void select(Position anchor, Caret head, bool isScrolling = true);
    void move(Move move, bool isSelecting);
    void movePage(bool isDown, bool isSelecting);
    void travel(bool isUndo);
    // On the newest pages; lays them out if they are missing. Where the text goes on that is edited: nothing
    // in the body while that is a header, and the other way round. While dragging, the closest place instead.
    std::optional<Caret> caretAt(QPointF at, bool isDragging = false);
    std::pair<Position, Position> unitAt(const Caret& caret) const;
    bool press(QPointF at, Unit unit); // false if there is no text to go to
    void drag(QPointF to);
    void endDrag();
    void scrollWhileDragging();

    DocumentSession& session_;
    Affinity affinity_ = Affinity::After;
    std::optional<Emu> wantedX_; // while up and down follow one another
    std::optional<PageRect> caretRect_;
    std::vector<PageRect> selected_;  // on the visible pages
    std::optional<PageRect> picture_; // the same: one that is selected as an object
    std::optional<Resizing> resizing_;
    std::optional<Moving> moving_;
    std::optional<Nudged> nudged_;
    bool keysSelect_ = false; // the selection is what Shift and a key to move have made
    std::optional<Pulling> pulling_;
    std::optional<BesideDrag> beside_;
    bool isCaretOn_ = true;
    QTimer blink_;

    Unit unit_ = Unit::Character;
    std::optional<std::pair<Position, Position>> dragged_; // what was selected when the button went down
    QPointF pointer_;                                      // while dragging or pulling
    QTimer dragScroll_;                                    // while the pointer is outside
    QPointF doubleClickedAt_;
    std::optional<std::uint64_t> doubleClickTime_; // of the event, in ms

    std::optional<Composition> composition_;
    bool isResetting_ = false; // what the input method sends now is not wanted

    enum class Brush : std::uint8_t { None, Once, Lasting };
    void takeBrush(Brush brush);
    std::optional<CopiedFormat> picked_;
    Brush brush_ = Brush::None;

    std::vector<Arrival> arrivals_;  // the first one is with the loader, or
    std::optional<NewImages> ready_; // it waits until nothing holds it
    int holds_ = 0;
    BackgroundJob loader_{this};
    std::optional<Caret> dropAt_; // while a file is dragged over the view

    std::shared_ptr<const FoundText> matches_;
    std::map<std::size_t, Marks> marks_; // of the pages that were seen since the search

    PagePainter painter_;
    ImageStore images_;
    double zoom_ = 1;
    std::vector<QRectF> places_; // of the pages, from the top of the document and the middle of its width
    std::map<std::size_t, Picture> pictures_;
    QTimer neighbours_; // draws the pages beside the visible ones when there is time
    QTimer gesture_;    // runs while the user zooms: pictures are scaled, and drawn again when it ends
    // Kept from one event to the next, because the scroll bars have whole pixels, and what is lost would add
    // up. Empty when the gesture ends and when the pages are arranged anew.
    std::optional<Held> held_;
    std::optional<EditedPart> edited_;
    bool isCaretCut_ = false; // in the end of a header that has no room on the page
    Selection bodySelection_; // that was there last
    Subscription changes_;
};

} // namespace de
