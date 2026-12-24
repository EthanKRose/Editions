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

} // namespace

void drawGreyBox(QPainter& painter, const QRectF& box, double pixel) {
    painter.fillRect(box, QColor(0xA0, 0xA0, 0xA0));
    const double edge = std::max(0.5, pixel);
    if (box.width() > 2 * edge && box.height() > 2 * edge)
        painter.fillRect(box.adjusted(edge, edge, -edge, -edge), QColor(0xE6, 0xE6, 0xE6));
}

void drawImage(QPainter& painter, const QRectF& box, const Image& image, ImageSource* source, double pixel) {
    constexpr double whole = 100'000;
    static constexpr double mostPixels = 1'000'000; // of a side: more than any picture has
    const Crop& crop = image.crop;
    const double across = 1 - crop.left / whole - crop.right / whole;
    const double down = 1 - crop.top / whole - crop.bottom / whole;
    if (box.isEmpty())
        return;
    // All of the picture, also what is cropped away.
    QRectF full;
    ImageSource::Answer found{{}, true};
    QSize pixels;
    const bool isShown = across > 0 && down > 0;
    if (isShown) {
        full.setSize(QSizeF(box.width() / across, box.height() / down));
        full.moveTopLeft(box.topLeft() -
                         QPointF(full.width() * crop.left / whole, full.height() * crop.top / whole));
        const auto count = [pixel](double length) {
            return std::max(qRound(std::min(length / pixel, mostPixels)), 1);
        };
        pixels = {count(full.width()), count(full.height())};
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
    const QTransform toDevice = painter.deviceTransform();
    if (found.image.size() == pixels && toDevice.type() <= QTransform::TxScale) {
        // Pixel by pixel, from a whole one on.
        const auto count = [pixel](double length) { return qRound(length / pixel); };
        const QRect part = QRect(count(visible.left() - full.left()), count(visible.top() - full.top()),
                                 count(visible.width()), count(visible.height())) &
                           found.image.rect();
        painter.setWorldTransform(toDevice.inverted() * painter.worldTransform());
        painter.drawImage(toDevice.map(visible.topLeft()).toPoint(), found.image, part);
    } else {
        const double x = found.image.width() / full.width(), y = found.image.height() / full.height();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(visible, found.image,
                          QRectF((visible.left() - full.left()) * x, (visible.top() - full.top()) * y,
                                 visible.width() * x, visible.height() * y));
    }
    painter.restore();
}

} // namespace de
