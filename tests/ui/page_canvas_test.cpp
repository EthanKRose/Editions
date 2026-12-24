#include "app/main_window.h"
#include "app/page_canvas.h"
#include "core/commands/sections.h"
#include "core/commands/text.h"
#include "platform/page_painter.h"
#include "platform/qt_text_shaper.h"
#include "ui/window_test.h"

#include <QBackingStore>
#include <QCursor>
#include <QGuiApplication>
#include <QImage>
#include <QNativeGestureEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPixmap>
#include <QPointingDevice>
#include <QRegion>
#include <QScrollBar>
#include <QThread>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>
#include <thread>

using namespace de;
using namespace de::test;

namespace {

// Where a place of the viewport is on a page, in points.
QPointF onPage(const PageCanvas& canvas, std::size_t page, QPointF place) {
    return (place - canvas.pageRect(page).topLeft()) / (canvas.zoom() * 96 / 72);
}
bool isClose(QPointF a, QPointF b, double most) {
    return std::abs(a.x() - b.x()) <= most && std::abs(a.y() - b.y()) <= most;
}

QImage shown(const PageCanvas& canvas) { return canvas.viewport()->grab().toImage(); }

// Whether the viewport shows this page as the painter draws it, wherever it is visible. The canvas must not
// have the focus, because then there is a caret as well. `most` is by how much a gray may differ.
bool showsPage(const PageCanvas& canvas, const LayoutState& state, std::size_t page, int most = 0) {
    // The picture of the screen, because the viewport can begin between two pixels of that.
    canvas.viewport()->repaint();
    const QWidget& window = *canvas.window();
    const auto* store = dynamic_cast<const QImage*>(window.backingStore()->paintDevice());
    if (!store)
        return false;
    const QImage view = store->convertToFormat(QImage::Format_RGB32);
    const double pixels = window.devicePixelRatioF();
    const QRectF viewport(canvas.viewport()->mapTo(&window, QPoint()), canvas.viewport()->size());
    const QRectF place = canvas.pageRect(page).translated(viewport.topLeft());
    const QRect area = QRectF(place.topLeft() * pixels, place.size() * pixels).toRect();
    QImage expected(area.size(), QImage::Format_RGB32);
    expected.fill(Qt::white);
    QPainter painter(&expected);
    painter.scale(canvas.zoom() * 96 / 72 * pixels, canvas.zoom() * 96 / 72 * pixels);
    PagePainter().paint(painter, *state.pages.at(page));
    painter.end();
    const QRect visible =
        area & QRectF(viewport.topLeft() * pixels, viewport.size() * pixels).toRect() & view.rect();
    if (visible.isEmpty())
        return false;
    for (int y = visible.top(); y <= visible.bottom(); ++y)
        for (int x = visible.left(); x <= visible.right(); ++x) {
            const QRgb a = view.pixel(x, y), b = expected.pixel(QPoint(x, y) - area.topLeft());
            if (a != b && (most == 0 || std::abs(qGray(a) - qGray(b)) > most))
                return false;
        }
    return true;
}

// Whether the viewport shows this page about where it is, though not sharp: the average gray of each square
// of 32 pixels is right. Only the part of the view that is `reach` times smaller must have text; beyond that
// there may be white paper.
bool looksLikePage(const PageCanvas& canvas, const LayoutState& state, std::size_t page, double reach) {
    static constexpr int side = 32;
    const QImage view = shown(canvas).convertToFormat(QImage::Format_RGB32);
    const double pixels = view.devicePixelRatio();
    QImage expected(view.size(), QImage::Format_RGB32);
    expected.fill(Qt::white);
    QPainter painter(&expected);
    painter.scale(pixels, pixels);
    painter.translate(canvas.pageRect(page).topLeft());
    painter.scale(canvas.zoom() * 96 / 72, canvas.zoom() * 96 / 72);
    PagePainter().paint(painter, *state.pages.at(page));
    painter.end();
    const QRect paper =
        QRectF(canvas.pageRect(page).topLeft() * pixels, canvas.pageRect(page).size() * pixels)
            .toAlignedRect()
            .adjusted(2, 2, -2, -2) &
        view.rect();
    const auto average = [](const QImage& image, int left, int top) {
        int sum = 0;
        for (int y = top; y < top + side; ++y)
            for (int x = left; x < left + side; ++x)
                sum += qGray(image.pixel(x, y));
        return sum / (side * side);
    };
    int squares = 0, dark = 0;
    for (int y = paper.top(); y + side <= paper.bottom(); y += side)
        for (int x = paper.left(); x + side <= paper.right(); x += side) {
            const int is = average(view, x, y), wanted = average(expected, x, y);
            const bool isBeyond = (x + side) * reach > view.width() || (y + side) * reach > view.height();
            if (std::abs(is - wanted) > 24 && !(isBeyond && is >= wanted))
                return false;
            ++squares;
            dark += wanted < 230 && !isBeyond ? 1 : 0;
        }
    return squares > 100 && dark > 10;
}

// On a screen with a pixel ratio of the test's choice.
class RatioCanvas : public PageCanvas {
public:
    using PageCanvas::PageCanvas;
    double ratio = 1;

protected:
    int metric(PaintDeviceMetric asked) const override {
        if (asked == PdmDevicePixelRatio)
            return qRound(ratio);
        if (asked == PdmDevicePixelRatioScaled)
            return qRound(ratio * devicePixelRatioFScale());
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (asked == PdmDevicePixelRatioF_EncodedA || asked == PdmDevicePixelRatioF_EncodedB)
            return encodeMetricF(asked, ratio);
#endif
        return PageCanvas::metric(asked);
    }
};

void turnWheel(const PageCanvas& canvas, QPointF at, int angle, Qt::KeyboardModifiers modifiers) {
    QWheelEvent event(at, canvas.viewport()->mapToGlobal(at), {}, {0, angle}, Qt::NoButton, modifiers,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(canvas.viewport(), &event);
}
void pinch(const PageCanvas& canvas, QPointF at, double by) {
    QNativeGestureEvent event(Qt::ZoomNativeGesture, QPointingDevice::primaryPointingDevice(), 2, at, at,
                              canvas.viewport()->mapToGlobal(at), by, {});
    QCoreApplication::sendEvent(canvas.viewport(), &event);
}

// Collects what is painted.
class PaintWatcher : public QObject {
public:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Paint)
            painted += static_cast<QPaintEvent*>(event)->region();
        return QObject::eventFilter(watched, event);
    }
    QRegion painted;
};

// 1000 by 1500 points, with ten lines of text that all are near the top.
Document largePage() {
    std::vector<Block> list;
    for (std::uint64_t i = 1; i <= 10; ++i) {
        Paragraph each = p(u"Words that are long enough to go through the whole view, and then a few more");
        each.id = {i};
        list.push_back(block(std::move(each)));
    }
    SectionProps props;
    props.pageWidth = pt(1000);
    props.pageHeight = pt(1500);
    Document result = withBody(newDocument(), BlockList(list));
    result.finalSection = ref(props);
    return result;
}

// A letter behind this place.
void type(MainWindow& window, Position at) {
    Editor& editor = window.session().editor();
    QVERIFY(editor.setSelection({at, at}).ok());
    QVERIFY(editor.run(insertText(editor.context(), u"x")).ok());
}

} // namespace

class PageCanvasTest : public WindowTest {
    Q_OBJECT

private slots:
    void aNewDocumentIsOneEmptyPage() {
        MainWindow window;
        QVERIFY(isReady(window));
        const SectionProps& section = *window.session().editor().document().finalSection;
        const QRectF page = window.canvas().pageRect(0);
        const double width = toPoints(section.pageWidth.value_or(0)) * 96 / 72;
        const double height = toPoints(section.pageHeight.value_or(0)) * 96 / 72;
        QVERIFY(std::abs(page.width() - width) <= 1);
        QVERIFY(std::abs(page.height() - height) <= 1);
        QCOMPARE(window.session().layout().pages().size(), std::size_t{1});
    }

    void pagesAreCentred() {
        MainWindow window(manyPages(3), fakeTools());
        QVERIFY(isReady(window));
        const PageCanvas& canvas = window.canvas();
        const QImage view = shown(canvas);
        const double pixels = view.devicePixelRatio();
        const QColor desk = view.pixelColor(1, 1);
        QVERIFY(desk != QColor(Qt::white));
        for (std::size_t page = 0; page < 3; ++page) {
            const QRectF place = canvas.pageRect(page);
            QVERIFY(std::abs(place.center().x() - canvas.viewport()->width() / 2.0) <= 1);
            const auto colorAt = [&](double x) {
                return view.pixelColor(static_cast<int>(x * pixels),
                                       static_cast<int>((place.top() + 3) * pixels));
            };
            QCOMPARE(colorAt(place.left() + 1), QColor(Qt::white));
            QCOMPARE(colorAt(place.right() - 2), QColor(Qt::white));
            QCOMPARE(colorAt(place.left() - 5), desk);
            QCOMPARE(colorAt(place.right() + 5), desk);
            if (page > 0)
                QVERIFY(place.top() > canvas.pageRect(page - 1).bottom() + 5);
        }
    }

    void pagesBeginAtWholePixelsOfTheScreen() {
        MainWindow window(manyPages(9), fakeTools());
        QVERIFY(isReady(window));
        PageCanvas& canvas = window.canvas();
        const double pixels = canvas.devicePixelRatioF();
        const QPointF corner = canvas.viewport()->mapTo(&window, QPoint());
        for (const double zoom : {1.0, 0.7, 1.33})
            for (const int scrolled : {0, 7, 100}) {
                canvas.setZoom(zoom);
                canvas.verticalScrollBar()->setValue(scrolled);
                for (std::size_t page = 0; page < 9; ++page) {
                    const QRectF place = canvas.pageRect(page).translated(corner);
                    for (const double edge : {place.left(), place.top(), place.right(), place.bottom()})
                        QVERIFY(std::abs(edge * pixels - std::round(edge * pixels)) < 1e-6);
                }
            }
    }

    void scrollingShowsTheRightPage() {
        MainWindow window(manyPages(30), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().clearFocus();
        type(window, {{1}, 0}); // so that the pages differ
        type(window, {{150}, 4});
        const PageCanvas& canvas = window.canvas();
        const LayoutState& state = window.session().layout().state();
        QCOMPARE(state.pages.size(), std::size_t{30});
        QVERIFY(showsPage(canvas, state, 0));
        QCOMPARE(canvas.verticalScrollBar()->value(), 0);
        canvas.verticalScrollBar()->setValue(canvas.verticalScrollBar()->maximum());
        QVERIFY(showsPage(canvas, state, 29));
        QVERIFY(canvas.pageRect(29).bottom() < canvas.viewport()->height());
        QVERIFY(canvas.pageRect(29).bottom() > canvas.viewport()->height() - 50);
        QVERIFY(!canvas.viewport()->rect().toRectF().intersects(canvas.pageRect(0)));
        // By the wheel, too.
        turnWheel(canvas, {100, 100}, 120, {});
        QVERIFY(canvas.verticalScrollBar()->value() < canvas.verticalScrollBar()->maximum());
        QCOMPARE(canvas.zoom(), 1.0);
    }

    void aPageWiderThanTheWindowCanBeScrolledSideways() {
        MainWindow window(manyPages(3), fakeTools());
        QVERIFY(isReady(window));
        PageCanvas& canvas = window.canvas();
        QCOMPARE(canvas.horizontalScrollBar()->maximum(), 0);
        window.resize(300, 300);
        canvas.setZoom(4);
        QVERIFY(canvas.pageRect(0).width() > canvas.viewport()->width());
        canvas.horizontalScrollBar()->setValue(0);
        QVERIFY(canvas.pageRect(0).left() >= 0);
        canvas.horizontalScrollBar()->setValue(canvas.horizontalScrollBar()->maximum());
        QVERIFY(canvas.pageRect(0).right() <= canvas.viewport()->width());
    }

    void zoomKeepsThePointUnderThePointer() {
        MainWindow window(manyPages(30), fakeTools());
        QVERIFY(isReady(window));
        PageCanvas& canvas = window.canvas();
        window.resize(400, 400);
        canvas.setZoom(3.5);
        canvas.verticalScrollBar()->setValue(canvas.verticalScrollBar()->maximum() / 2);
        canvas.horizontalScrollBar()->setValue(canvas.horizontalScrollBar()->maximum() / 2);
        const std::size_t page = canvas.currentPage();
        const QPointF place =
            canvas.viewport()->rect().toRectF().intersected(canvas.pageRect(page)).center() + QPointF(20, 10);
        const QPointF point = onPage(canvas, page, place);
        // One point is almost five pixels, and scroll bars have whole ones.
        for (const int angle : {-120, 240, -240, 60}) {
            const double before = canvas.zoom();
            turnWheel(canvas, place, angle, Qt::ControlModifier);
            QVERIFY(angle > 0 ? canvas.zoom() > before : canvas.zoom() < before);
            QVERIFY(isClose(onPage(canvas, page, place), point, 0.5));
        }
        for (const double by : {-0.1, 0.05, 0.1}) {
            const double before = canvas.zoom();
            pinch(canvas, place, by);
            QVERIFY(std::abs(canvas.zoom() - std::min(before * (1 + by), 4.0)) < 1e-9);
            QVERIFY(isClose(onPage(canvas, page, place), point, 0.5));
        }
    }

    // A trackpad sends hundreds of events, each of which moves the view by less than a pixel.
    void manySmallZoomsKeepThePointUnderThePointer() {
        MainWindow window(largePage());
        QVERIFY(isReady(window));
        PageCanvas& canvas = window.canvas();
        window.resize(500, 500);
        canvas.setZoom(2);
        canvas.verticalScrollBar()->setValue(canvas.verticalScrollBar()->maximum() / 2);
        canvas.horizontalScrollBar()->setValue(canvas.horizontalScrollBar()->maximum() / 2);
        const QPointF place(130, 90);
        const auto pinchOften = [&](int times, double by) {
            const QPointF point = onPage(canvas, 0, place);
            for (int i = 0; i < times; ++i) {
                pinch(canvas, place, by);
                // Two roundings: scroll bars have whole logical pixels, and pages begin at whole ones of the
                // device. This is in points.
                const double most = (0.5 + 0.5 / canvas.devicePixelRatioF()) / (canvas.zoom() * 96 / 72);
                QVERIFY(isClose(onPage(canvas, 0, place), point, most + 1e-6));
            }
        };
        pinchOften(300, 0.002);
        // What scrolls in between puts another point there.
        canvas.verticalScrollBar()->setValue(canvas.verticalScrollBar()->value() + 60);
        pinchOften(300, -0.002);
        // As does the edge of the document, where the view cannot follow, from the next gesture on.
        canvas.verticalScrollBar()->setValue(0);
        canvas.horizontalScrollBar()->setValue(0);
        const QPointF before = onPage(canvas, 0, place);
        pinch(canvas, place, -0.4);
        QVERIFY(!isClose(onPage(canvas, 0, place), before, 10));
        QTest::qWait(400); // the gesture is over
        pinchOften(100, 0.005);
    }

    // Pages can get other places in the middle of a gesture. Then what is under the pointer now stays there.
    void aZoomGestureGoesOnWhereThePagesAreNow() {
        MainWindow window(manyPages(30), fakeTools());
        QVERIFY(isReady(window));
        PageCanvas& canvas = window.canvas();
        canvas.verticalScrollBar()->setValue(canvas.verticalScrollBar()->maximum() / 2);
        const QPointF place(300, 100);
        pinch(canvas, place, 0.001);
        const int scrolled = canvas.verticalScrollBar()->value();
        Editor& editor = window.session().editor();
        const SectionProps& old = *editor.document().finalSection;
        const auto higher =
            SectionPropsPatch()
                .set(&SectionProps::pageHeight, old.pageHeight.value_or(0) + fromPoints(30))
                .set(&SectionProps::marginBottom, old.marginBottom.value_or(0) + fromPoints(30));
        QVERIFY(editor.run(applySectionProps(editor.context(), higher, SectionScope::Document)).ok());
        QCOMPARE(canvas.verticalScrollBar()->value(), scrolled);
        std::size_t page = 0;
        while (canvas.pageRect(page).bottom() < place.y())
            ++page;
        const QPointF now = onPage(canvas, page, place);
        pinch(canvas, place, 0.001);
        QVERIFY(isClose(onPage(canvas, page, place), now, 2));
    }

    void aZoomGestureShowsScaledPicturesUntilItEnds() {
        MainWindow window(largePage());
        QVERIFY(isReady(window));
        window.resize(700, 500);
        PageCanvas& canvas = window.canvas();
        canvas.clearFocus();
        const LayoutState& state = window.session().layout().state();
        for (const double zoom : {1.0, 4.0}) { // with a picture of the page, and of a part of it
            canvas.setZoom(zoom);
            canvas.verticalScrollBar()->setValue(zoom > 1 ? 350 : 0); // to the text
            QVERIFY(showsPage(canvas, state, 0, 8));
            const std::size_t bytes = canvas.pictureBytes();
            pinch(canvas, {0, 0}, -0.1);
            QVERIFY(looksLikePage(canvas, state, 0, zoom > 1 ? 1 / 0.9 : 1));
            QCOMPARE(canvas.pictureBytes(), bytes); // not drawn again
            QVERIFY(!showsPage(canvas, state, 0, 8));
            QTRY_VERIFY(showsPage(canvas, state, 0, 8)); // sharp, without another event
        }
    }

    void anotherPixelRatioMakesNewPictures() {
        DocumentSession session(largePage(), {});
        RatioCanvas canvas(session);
        canvas.resize(500, 400);
        canvas.setZoom(0.331); // 441 pixels wide, and then 1324
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QTRY_VERIFY(canvas.pictureBytes() > 0);
        PaintWatcher watcher;
        canvas.viewport()->installEventFilter(&watcher);
        canvas.ratio = 3;
        QEvent changed(QEvent::DevicePixelRatioChange);
        QCoreApplication::sendEvent(canvas.viewport(), &changed);
        const QSizeF page = canvas.pageRect(0).size() * 3; // whole pixels of the new screen
        QVERIFY(std::abs(page.width() - 1324) < 1e-6);
        QTRY_COMPARE(canvas.pictureBytes(), static_cast<std::size_t>(std::lround(page.width())) *
                                                static_cast<std::size_t>(std::lround(page.height())) * 4);
        QCOMPARE(watcher.painted.boundingRect(), canvas.viewport()->rect());
    }

    void zoomHasLimitsAndNeverChangesALine() {
        MainWindow window(manyPages(3), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().clearFocus();
        PageCanvas& canvas = window.canvas();
        const std::vector<Ref<PageLayout>> pages = window.session().layout().state().pages;
        for (int i = 0; i < 20; ++i)
            pinch(canvas, {100, 100}, 0.5);
        QCOMPARE(canvas.zoom(), 4.0);
        QTRY_VERIFY(showsPage(canvas, window.session().layout().state(), 0)); // sharp again
        for (int i = 0; i < 20; ++i)
            pinch(canvas, {100, 100}, -0.5);
        QCOMPARE(canvas.zoom(), 0.25);
        QTRY_VERIFY(showsPage(canvas, window.session().layout().state(), 2));
        QVERIFY(pages == window.session().layout().state().pages);
    }

    void onlyVisiblePagesAndTheirNeighboursAreKept() {
        MainWindow window(manyPages(60), fakeTools());
        QVERIFY(isReady(window));
        const PageCanvas& canvas = window.canvas();
        const auto expected = [&canvas] {
            std::vector<std::size_t> result;
            const QRectF view = canvas.viewport()->rect().toRectF();
            for (std::size_t i = 0; i < 60; ++i)
                if ((i > 0 && canvas.pageRect(i - 1).intersects(view)) ||
                    canvas.pageRect(i).intersects(view) ||
                    (i + 1 < 60 && canvas.pageRect(i + 1).intersects(view)))
                    result.push_back(i);
            return result;
        };
        QTRY_COMPARE(canvas.cachedPages(), expected());
        QVERIFY(canvas.cachedPages().front() == 0);
        canvas.verticalScrollBar()->setValue(canvas.verticalScrollBar()->maximum() / 2);
        QTRY_COMPARE(canvas.cachedPages(), expected());
        QVERIFY(canvas.cachedPages().front() > 0 && canvas.cachedPages().back() < 59);
    }

    // A whole picture of this page would take 170 MB, and drawing the view for each frame takes too long.
    void aVeryLargePageHasAPictureOfWhatIsVisible() {
        MainWindow window(largePage());
        QVERIFY(isReady(window));
        PageCanvas& canvas = window.canvas();
        canvas.clearFocus();
        const LayoutState& state = window.session().layout().state();
        canvas.setZoom(4);
        const auto isRight = [&] {
            const QSizeF view = canvas.viewport()->size().toSizeF() * canvas.devicePixelRatioF();
            // On a sharp screen, the edges of large letters are rounded in another way from another corner.
            return showsPage(canvas, state, 0, 8) && canvas.cachedPages() == std::vector<std::size_t>{0} &&
                   static_cast<double>(canvas.pictureBytes()) <= (view.width() + 2) * (view.height() + 2) * 4;
        };
        QVERIFY(isRight());
        QScrollBar &down = *canvas.verticalScrollBar(), &right = *canvas.horizontalScrollBar();
        down.setValue(400);
        QVERIFY(isRight());
        right.setValue(right.value() + 37);
        down.setValue(371);
        QVERIFY(isRight());
        type(window, {{2}, 0});
        QVERIFY(isRight());
        down.setValue(down.value() + 55);
        type(window, {{3}, 0});
        QVERIFY(isRight());
        right.setValue(right.value() - 90);
        QVERIFY(isRight());
        down.setValue(down.maximum()); // nothing of the old picture is left
        QVERIFY(isRight());
        down.setValue(300);
        canvas.setZoom(3.9);
        QVERIFY(isRight());
    }

    void anEditRepaintsOnlyWhatChanged() {
        MainWindow window(manyPages(3), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().clearFocus();
        const PageCanvas& canvas = window.canvas();
        const LayoutState& state = window.session().layout().state();
        QVERIFY(showsPage(canvas, state, 0));
        type(window, {{7}, 0}); // the caret comes here first
        QVERIFY(showsPage(canvas, state, 1));
        QCoreApplication::processEvents();
        PaintWatcher watcher;
        canvas.viewport()->installEventFilter(&watcher);
        type(window, {{7}, 1}); // the second line of the second page
        QTRY_VERIFY(!watcher.painted.isEmpty());
        const QRectF page = canvas.pageRect(1);
        const QRectF painted = watcher.painted.boundingRect();
        QVERIFY(painted.top() >= page.top());
        QVERIFY(painted.height() < page.height() * 2 / 3);
        for (std::size_t i = 0; i < 3; ++i)
            QVERIFY(showsPage(canvas, state, i));
    }

    void pagesThatComeAndGoAreShown() {
        MainWindow window(manyPages(2), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().clearFocus();
        const PageCanvas& canvas = window.canvas();
        const LayoutState& state = window.session().layout().state();
        Editor& editor = window.session().editor();
        QVERIFY(editor.setSelection({{{3}, 2}, {{3}, 2}}).ok());
        QVERIFY(editor.run(splitParagraph(editor.context())).ok());
        QTRY_COMPARE(state.pages.size(), std::size_t{3});
        for (std::size_t i = 0; i < 3; ++i)
            QVERIFY(showsPage(canvas, state, i));
        QVERIFY(editor.undo());
        QCOMPARE(state.pages.size(), std::size_t{2});
        QVERIFY(showsPage(canvas, state, 1));
    }

    void layoutIsUrgentAsFarAsTheViewGoes() {
        LayoutTools tools = fakeTools();
        tools.clock = [] { return std::chrono::steady_clock::time_point(); }; // the budget is never over
        MainWindow window(manyPages(60), tools);
        QVERIFY(isReady(window));
        const PageCanvas& canvas = window.canvas();
        canvas.verticalScrollBar()->setValue(canvas.verticalScrollBar()->maximum() / 2);
        std::size_t last = 0;
        while (canvas.pageRect(last + 1).top() < canvas.viewport()->height())
            ++last;
        QVERIFY(last > 20 && last < 50);
        Editor& editor = window.session().editor();
        QVERIFY(editor.setSelection({{{1}, 2}, {{1}, 2}}).ok());
        QVERIFY(editor.run(splitParagraph(editor.context())).ok()); // moves all lines
        QVERIFY(!window.session().layout().state().isComplete());
        QCOMPARE(window.session().layout().state().pages.size(), last + 1);
    }

    void aLongWaitShowsAWaitCursor() {
        // Sees which cursor there is while text is shaped.
        class Watcher final : public TextShaper {
        public:
            explicit Watcher(bool& sawWait) : sawWait_(sawWait) {}
            Ref<ShapedText> shape(std::u16string_view text, std::span<const StyledSpan> spans,
                                  Direction base) override {
                if (std::this_thread::get_id() == own_ && isMain_ && QGuiApplication::overrideCursor())
                    sawWait_ = QGuiApplication::overrideCursor()->shape() == Qt::WaitCursor;
                return shaper_.shape(text, spans, base);
            }
            std::span<const Cluster> clusters(const ShapedText& text) const override {
                return shaper_.clusters(text);
            }
            LineGlyphs line(const ShapedText& text, std::uint32_t begin, std::uint32_t end) override {
                return shaper_.line(text, begin, end);
            }
            FontMetrics metrics(const FontRequest& font) override { return shaper_.metrics(font); }

        private:
            FakeShaper shaper_;
            bool& sawWait_;
            std::thread::id own_ = std::this_thread::get_id();
            bool isMain_ = QThread::isMainThread();
        };
        bool sawWait = false;
        int milliseconds = 1;
        std::chrono::steady_clock::time_point now;
        LayoutTools tools;
        tools.makeShaper = [&sawWait] { return std::make_unique<Watcher>(sawWait); };
        tools.clock = [&] { return now += std::chrono::milliseconds{milliseconds}; };
        tools.workerDelay = std::chrono::hours{1};
        std::vector<Block> list;
        for (std::size_t i = 0; i < 300; ++i) { // no two alike, so that each is shaped
            Paragraph each = p(QString::number(i).toStdU16String());
            each.id = {i + 1};
            list.push_back(block(std::move(each)));
        }
        LayoutController controller(nullptr, tools);
        controller.setDocument(withBody(pages(p()), BlockList(list)));
        controller.ensureLaidOut({{100}, 0});
        QVERIFY(!sawWait);
        milliseconds = 10;
        controller.ensureLaidOut({{200}, 0});
        QVERIFY(sawWait);
        QVERIFY(!QGuiApplication::overrideCursor());
        sawWait = false;
        controller.ensurePage(59);
        QVERIFY(sawWait);
        QVERIFY(!QGuiApplication::overrideCursor());
    }
};

QTEST_MAIN(PageCanvasTest)
#include "page_canvas_test.moc"
