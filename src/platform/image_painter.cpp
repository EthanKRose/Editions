#include "platform/image_painter.h"

#include "platform/image_source.h"

#include <QColor>
#include <QLineF>
#include <QPainter>
#include <QPen>
#include <QPoint>
#include <QRect>
#include <QTransform>

#include <algorithm>
#include <cmath>

namespace de {

namespace {

// A picture frame that is crossed out.
void drawDamagedSign(QPainter& painter, const QRectF& box, double pixel) {
    const double side = std::min({24.0, box.width() * 0.6, box.height() * 0.6});
    if (side < 4 * pixel)
        return;
    QRectF frame(0, 0, side, side * 0.8);
    frame.moveCenter(box.center());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(QColor(0x60, 0x60, 0x60), std::max(side / 14, pixel)));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(frame);
    painter.drawLine(QLineF(frame.topLeft(), frame.bottomRight()));
    painter.drawLine(QLineF(frame.bottomLeft(), frame.topRight()));
    painter.restore();
}

// Whether the painter turns nothing, so that a box can have whole pixels.
bool isUpright(const QTransform& toDevice) { return toDevice.type() <= QTransform::TxScale; }

} // namespace

QRect pixelsOf(const QRectF& box) {
    static constexpr double most = 1e9, sameness = 1e-4;
    const auto rounded = [](double edge) {
        return static_cast<int>(std::floor(std::clamp(edge, -most, most) + 0.5 + sameness));
    };
    const QPoint from(rounded(box.left()), rounded(box.top()));
    return {from, QSize(std::max(rounded(box.right()) - from.x(), 1),
                        std::max(rounded(box.bottom()) - from.y(), 1))};
}

void drawGreyBox(QPainter& painter, const QRectF& place, double pixel) {
    const QTransform toDevice = painter.deviceTransform();
    const QRectF box = isUpright(toDevice)
                           ? toDevice.inverted().mapRect(pixelsOf(toDevice.mapRect(place)).toRectF())
                           : place;
    painter.fillRect(box, QColor(0xA0, 0xA0, 0xA0));
    const double edge = std::max(0.5, pixel);
    if (box.width() > 2 * edge && box.height() > 2 * edge)
        painter.fillRect(box.adjusted(edge, edge, -edge, -edge), QColor(0xE6, 0xE6, 0xE6));
}

void drawImage(QPainter& painter, const QRectF& box, const Image& image, ImageSource* source, double pixel) {
    constexpr double whole = 100'000;
    static constexpr int mostPixels = 1'000'000; // of a side: more than any picture has
    const Crop& crop = image.crop;
    const double across = 1 - crop.left / whole - crop.right / whole;
    const double down = 1 - crop.top / whole - crop.bottom / whole;
    if (box.isEmpty())
        return;
    const QTransform toDevice = painter.deviceTransform();
    // All of the picture, also what is cropped away.
    QRectF full;
    QRect fullPixels; // on the device, if it is upright
    ImageSource::Answer found{{}, true};
    const bool isShown = across > 0 && down > 0;
    if (isShown) {
        full.setSize(QSizeF(box.width() / across, box.height() / down));
        full.moveTopLeft(box.topLeft() -
                         QPointF(full.width() * crop.left / whole, full.height() * crop.top / whole));
        const auto count = [pixel](double length) {
            return std::max(qRound(std::min<double>(length / pixel, mostPixels)), 1);
        };
        QSize pixels(count(full.width()), count(full.height()));
        // Exactly those of its place, of which there can be one more or less, as it depends on where it
        // begins.
        if (isUpright(toDevice)) {
            fullPixels = pixelsOf(toDevice.mapRect(full));
            pixels = fullPixels.size().boundedTo({mostPixels, mostPixels});
        }
        found = source ? source->find(image, pixels) : ImageSource::Answer();
    }
    if (found.image.isNull()) {
        drawGreyBox(painter, box, pixel);
        if (found.isDamaged)
            drawDamagedSign(painter, box, pixel);
        return;
    }

    const QRectF visible = box & full;
    painter.save();
    const double x = found.image.width() / full.width(), y = found.image.height() / full.height();
    QRectF part((visible.left() - full.left()) * x, (visible.top() - full.top()) * y, visible.width() * x,
                visible.height() * y);
    if (isUpright(toDevice)) {
        const QRect place = pixelsOf(toDevice.mapRect(visible));
        // Pixel by pixel if there are as many. Not all of a place of less than a pixel may be in the picture.
        const bool isSharp = found.image.size() == fullPixels.size() && fullPixels.contains(place);
        if (isSharp)
            part = place.translated(-fullPixels.topLeft()).toRectF();
        painter.setRenderHint(QPainter::SmoothPixmapTransform, !isSharp);
        painter.setWorldTransform(toDevice.inverted() * painter.worldTransform());
        painter.drawImage(place.toRectF(), found.image, part);
    } else {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(visible, found.image, part);
    }
    painter.restore();
}

} // namespace de
