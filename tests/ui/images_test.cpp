#include "platform/placed_images.h"
#include "support/pictures.h"
#include "ui/editing.h"

#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QPaintEvent>
#include <QRegion>
#include <QTest>
#include <QWheelEvent>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// A body of 400 by 300 points; 1 is the first paragraph.
template <class... Parts> Document paper(Parts... parts) {
    Document result = doc(std::move(parts)...);
    result.finalSection = ref(section(400, 300));
    return result;
}

// With many pixels in a small place.
Image photo(int width = 600, int height = 400) {
    Image result = imageOf(quarters(width, height));
    result.width = pt(60);
    result.height = pt(40);
    return result;
}

std::vector<PlacedImage> imagesOn(MainWindow& window, std::size_t page = 0) {
    return placedImages(*window.session().layout().state().pages.at(page));
}
// In the viewport.
QRectF areaOf(MainWindow& window, const Rect& rect, std::size_t page = 0) {
    const double scale = window.canvas().zoom() * 96 / 72;
    return {window.canvas().pageRect(page).topLeft() + QPointF(toPoints(rect.x), toPoints(rect.y)) * scale,
            QSizeF(toPoints(rect.width), toPoints(rect.height)) * scale};
}
QRectF imageArea(MainWindow& window, std::size_t index = 0, std::size_t page = 0) {
    const std::vector<PlacedImage> all = imagesOn(window, page);
    return index < all.size() ? areaOf(window, all[index].rect, page) : QRectF();
}
QPointF inside(const QRectF& area, double right, double down) {
    return area.topLeft() + QPointF(area.width() * right, area.height() * down);
}
// Whether quarters() are painted there, whatever lies over the middle.
bool showsQuarters(const QImage& view, const QRectF& area) {
    return colorAt(view, inside(area, 0.2, 0.2)) == QColor(Qt::red) &&
           colorAt(view, inside(area, 0.8, 0.2)) == QColor(Qt::green) &&
           colorAt(view, inside(area, 0.2, 0.8)) == QColor(Qt::blue) &&
           colorAt(view, inside(area, 0.8, 0.8)) == QColor(Qt::yellow);
}
bool showsImage(MainWindow& window, std::size_t index = 0, std::size_t page = 0) {
    return showsQuarters(shown(window), imageArea(window, index, page));
}

class PaintWatcher : public QObject {
public:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Paint)
            painted += static_cast<QPaintEvent*>(event)->region();
        return QObject::eventFilter(watched, event);
    }
    QRegion painted;
};

} // namespace

class ImagesTest : public WindowTest {
    Q_OBJECT

private slots:
    void cleanup() { QGuiApplication::clipboard()->clear(); }

    // ---- On the page ----

    void aPictureIsPaintedWhenItIsReady() {
        MainWindow window(paper(p(), p({obj(imageOf(quarters(60, 40)))}), p()), fakeTools());
        window.show();
        // Nothing takes a result before events are handled.
        QCOMPARE(colorAt(shown(window), inside(imageArea(window), 0.2, 0.2)), QColor(0xE6, 0xE6, 0xE6));
        QTRY_VERIFY(showsImage(window));
    }

    void onlyItsPlaceIsPaintedAgain() {
        MainWindow window(paper(p(), p({obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().clearFocus();
        QTRY_VERIFY(showsImage(window));
        window.canvas().setZoom(0.5); // in another size, and at once the old one
        window.canvas().viewport()->repaint();
        QVERIFY(showsImage(window));
        PaintWatcher watcher;
        window.canvas().viewport()->installEventFilter(&watcher);
        QTRY_VERIFY(!watcher.painted.isEmpty());
        const QRectF area = imageArea(window).adjusted(-3, -3, 3, 3);
        QVERIFY(area.contains(watcher.painted.boundingRect().toRectF()));
        QVERIFY(showsImage(window));
    }

    void picturesInCellsAndHeadersAreShown() {
        SectionProps headed = section(400, 300);
        headed.marginTop = pt(50);
        headed.marginHeader = pt(5);
        headed.headerDefault = StoryId{2};
        Document document = doc(table(row(cell(p()), cell(p({obj(imageOf(quarters(60, 40)))})))), p(),
                                story(StoryKind::Header, p({obj(imageOf(quarters(80, 30)))})));
        document.finalSection = ref(headed);
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        QCOMPARE(imagesOn(window).size(), std::size_t{2});
        QTRY_VERIFY(showsImage(window, 0) && showsImage(window, 1));
    }

    void editsAndUndoWhileAPictureIsDecoded() {
        MainWindow window(paper(p(u"a"), p({obj(photo())}), p()), fakeTools());
        QVERIFY(window.session().editor().setSelection({at(1, 1), at(1, 1)}).ok());
        window.show();
        window.canvas().viewport()->repaint();
        press(window, Qt::Key_Return); // moves it
        window.canvas().viewport()->repaint();
        press(window, "undo");
        window.canvas().viewport()->repaint();
        press(window, "redo");
        QTRY_VERIFY(showsImage(window));
    }

    void aWindowClosesWhileAPictureIsDecoded() {
        const Document document = paper(p({obj(photo(2000, 1500))}));
        for (int i = 0; i < 5; ++i) {
            MainWindow window(document, fakeTools());
            window.show();
            window.canvas().viewport()->repaint();
        }
    }

    void aDamagedPictureLeavesTheRestAsItWas() {
        MainWindow window(
            paper(p({obj(imageOf(bytesOf("no picture"), 60, 40))}), p({obj(imageOf(quarters(60, 40)))})),
            fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(showsImage(window, 1));
        const auto middle = [&] { return colorAt(shown(window), imageArea(window).center()); };
        QTRY_VERIFY(middle() != QColor(0xE6, 0xE6, 0xE6)); // the sign
        QCOMPARE(colorAt(shown(window), inside(imageArea(window), 0.1, 0.5)), QColor(0xE6, 0xE6, 0xE6));
    }

    void aPictureComesDuringAZoomGesture() {
        MainWindow window(paper(p({obj(photo())})), fakeTools());
        QVERIFY(isReady(window));
        const QPointF place = window.canvas().viewport()->rect().toRectF().center();
        for (const int angle : {120, 120, -120, -120}) { // and back to where it began
            QWheelEvent event(place, window.canvas().viewport()->mapToGlobal(place), {}, {0, angle},
                              Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window.canvas().viewport(), &event);
            QTest::qWait(10);
        }
        QTRY_VERIFY(showsImage(window));
    }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen"); // never the clipboard of the person at this computer
    const QApplication app(argc, argv);
    ImagesTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "images_test.moc"
