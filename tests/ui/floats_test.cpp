#include "core/commands/images.h"
#include "platform/placed_images.h"
#include "support/pictures.h"
#include "ui/controls.h"
#include "ui/editing.h"

#include <QColor>
#include <QImage>
#include <QMouseEvent>
#include <QPointF>
#include <QRectF>
#include <QTest>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// 60 by 40 points in one color.
Image plain(Qt::GlobalColor color, const ImageLayout& layout = {}) {
    QImage pixels(6, 4, QImage::Format_RGB32);
    pixels.fill(color);
    Image result = imageOf(pixels);
    result.width = pt(60);
    result.height = pt(40);
    result.layout = layout;
    return result;
}
ImageLayout placed(WrapMode wrap, double x, double y, std::uint32_t order = 0) {
    FloatLayout result;
    result.wrap = wrap;
    result.horizontal.offset = pt(x);
    result.vertical.offset = pt(y);
    result.stackOrder = order;
    return result;
}
template <class... Parts> Document paper(Parts... parts) {
    Document result = doc(std::move(parts)...);
    result.finalSection = ref(section(400, 300));
    return result;
}

PlacedImage pictureAt(MainWindow& window, Position position) {
    for (const PlacedImage& each : placedImages(*window.session().layout().state().pages.at(0)))
        if (each.at == position)
            return each;
    qFatal("no picture there");
    return {}; // MSVC does not see that qFatal() ends the program
}
QRectF areaOf(MainWindow& window, const Rect& rect) {
    const double scale = window.canvas().zoom() * 96 / 72;
    return {window.canvas().pageRect(0).topLeft() + QPointF(toPoints(rect.x), toPoints(rect.y)) * scale,
            QSizeF(toPoints(rect.width), toPoints(rect.height)) * scale};
}
void clickAt(MainWindow& window, QPointF place) {
    QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, {}, place.toPoint());
}
bool isSelected(MainWindow& window, Position place) {
    return selection(window) == Selection{place, {place.block, place.offset + 1}};
}
// Whether the frame of a selected picture has a handle at this corner.
bool hasHandle(MainWindow& window, QPointF corner) {
    const QImage view = shown(window);
    const auto isMarked = [&view](QPointF at) {
        const QColor color = colorAt(view, at);
        return color != QColor(Qt::red) && color != QColor(Qt::green) && color != QColor(Qt::white);
    };
    return isMarked(corner + QPointF(0, 4)) || isMarked(corner + QPointF(4, 0));
}

} // namespace

class FloatsTest : public QObject {
    Q_OBJECT

private slots:
    void aPictureStaysWhereItIsWhenItLeavesItsLine() {
        ParagraphProps props;
        props.spaceBefore = pt(12);
        const Position picture = at(2, 8);
        for (const auto& [name, mode] :
             {std::pair{"Square", WrapMode::Square}, std::pair{"Top and Bottom", WrapMode::TopAndBottom},
              std::pair{"Behind Text", WrapMode::Behind}, std::pair{"In Front of Text", WrapMode::InFront}}) {
            MainWindow window(
                paper(p(u"above"), with(props, p({r(u"one\ntwo "), obj(plain(Qt::red)), r(u"three")}))),
                fakeTools());
            QVERIFY(isReady(window));
            QVERIFY(window.session().editor().setSelection({picture, at(2, 9)}).ok());
            const Rect before = pictureAt(window, picture).rect;
            QVERIFY(before.x > pt(20) && before.y > pt(30));
            choiceOf(window, "wrapText", name)->trigger();
            QVERIFY(isReady(window));
            const PlacedImage now = pictureAt(window, picture);
            QVERIFY(now.image->layout && now.image->layout->wrap == mode);
            QVERIFY2(now.rect == before, name);
            QVERIFY(isSelected(window, picture));
            for (const QPointF& corner : {areaOf(window, before).topLeft(), areaOf(window, before).topRight(),
                                          areaOf(window, before).bottomRight()})
                QVERIFY2(hasHandle(window, corner), name);
        }
    }

    void aClickSelectsThePictureInFront() {
        MainWindow window(
            paper(p({obj(plain(Qt::red, placed(WrapMode::InFront, 100, 50, 7))),
                     obj(plain(Qt::green, placed(WrapMode::InFront, 130, 60, 3))), r(u"text")})),
            fakeTools());
        QVERIFY(isReady(window));
        const QRectF front = areaOf(window, pictureAt(window, at(1, 0)).rect);
        const QRectF back = areaOf(window, pictureAt(window, at(1, 1)).rect);
        QVERIFY(front.intersects(back));
        QTRY_COMPARE(colorAt(shown(window), (front & back).center()), QColor(Qt::red));
        clickAt(window, (front & back).center());
        QVERIFY(isSelected(window, at(1, 0)));
        clickAt(window, back.bottomRight() - QPointF(5, 5));
        QVERIFY(isSelected(window, at(1, 1)));
        QTRY_VERIFY(hasHandle(window, back.bottomRight()));
        clickAt(window, front.topLeft() - QPointF(10, 10));
        QCOMPARE(selection(window).anchor, selection(window).head);
    }

    void aClickOnALineOverAPictureIsOneInTheText() {
        MainWindow window(paper(p({obj(plain(Qt::green, placed(WrapMode::Behind, 100, 0))), r(u"words")})),
                          fakeTools());
        QVERIFY(isReady(window));
        const QRectF area = areaOf(window, pictureAt(window, at(1, 0)).rect);
        QTRY_COMPARE(colorAt(shown(window), area.center() + QPointF(0, 10)), QColor(Qt::green));
        click(window, at(1, 3));
        QCOMPARE(selection(window), (Selection{at(1, 3), at(1, 3)}));
        const QPointF behindTheEnd(area.left() + area.width() / 4, area.top() + 4); // of the line
        clickAt(window, behindTheEnd);
        QCOMPARE(selection(window), (Selection{at(1, 6), at(1, 6)}));
        clickAt(window, area.center() + QPointF(0, 10));
        QVERIFY(isSelected(window, at(1, 0)));
        clickAt(window, behindTheEnd);
        QVERIFY(!isSelected(window, at(1, 0)));
        QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, Qt::ControlModifier,
                          behindTheEnd.toPoint());
        QVERIFY(isSelected(window, at(1, 0)));
    }

    // The picture grows at the corner that is pulled, and the text goes around its new size.
    void aPictureBesideTheTextIsResized() {
        MainWindow window(paper(p({obj(plain(Qt::red, placed(WrapMode::Square, 100, 0))),
                                   r(std::u16string(60, u'a') + u" " + std::u16string(20, u'b'))})),
                          fakeTools());
        QVERIFY(isReady(window));
        const Rect before = pictureAt(window, at(1, 0)).rect;
        clickAt(window, areaOf(window, before).center());
        QVERIFY(isSelected(window, at(1, 0)));
        const QPointF corner = areaOf(window, before).bottomRight(), by(30, 20);
        QWidget* view = window.canvas().viewport();
        QTest::mousePress(view, Qt::LeftButton, {}, corner.toPoint());
        QMouseEvent move(QEvent::MouseMove, corner + by, view->mapToGlobal(corner + by), Qt::NoButton,
                         Qt::LeftButton, {});
        QCoreApplication::sendEvent(view, &move);
        QTest::mouseRelease(view, Qt::LeftButton, {}, (corner + by).toPoint());
        QVERIFY(isReady(window));
        const Rect now = pictureAt(window, at(1, 0)).rect;
        QVERIFY(now.x == before.x && now.y == before.y);
        QVERIFY(now.width > before.width + pt(10) && now.height > before.height + pt(5));
        QTRY_VERIFY(hasHandle(window, areaOf(window, now).bottomRight()));
    }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen"); // never the clipboard of the person at this computer
    const QApplication app(argc, argv);
    FloatsTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "floats_test.moc"
