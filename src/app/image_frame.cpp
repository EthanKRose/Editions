#include "app/image_frame.h"

#include <QColor>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <limits>

namespace de {

namespace {

constexpr FrameHandle handles[] = {{-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}};
constexpr double side = 9, reach = 9; // of a handle, and how far from its middle it can be hit

QPointF placeOf(const QRectF& frame, const FrameHandle& handle) {
    const double width = std::max(frame.width(), 4 * reach), height = std::max(frame.height(), 4 * reach);
    return frame.center() + QPointF(handle.across * width / 2, handle.down * height / 2);
}

} // namespace

std::optional<FrameHandle> handleAt(const QRectF& frame, QPointF at) {
    std::optional<FrameHandle> result;
    double closest = std::numeric_limits<double>::max();
    for (const FrameHandle& each : handles) {
        const QPointF away = at - placeOf(frame, each);
        const double distance = QPointF::dotProduct(away, away);
        if (std::abs(away.x()) <= reach && std::abs(away.y()) <= reach && distance < closest) {
            closest = distance;
            result = each;
        }
    }
    return result;
}

Qt::CursorShape cursorOf(const FrameHandle& handle) {
    if (handle.down == 0)
        return Qt::SizeHorCursor;
    if (handle.across == 0)
        return Qt::SizeVerCursor;
    return handle.across == handle.down ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
}

void drawImageFrame(QPainter& painter, const QRectF& frame, const QColor& color) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(QPen(color, 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(frame);
    painter.setBrush(Qt::white);
    for (const FrameHandle& each : handles) {
        QRectF square(0, 0, side, side);
        square.moveCenter(placeOf(frame, each));
        painter.drawRect(square);
    }
    painter.restore();
}

// Dashed on white, so that it shows on any picture.
void drawOutline(QPainter& painter, const QRectF& outline, const QColor& color) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(Qt::white, 2));
    painter.drawRect(outline);
    painter.setPen(QPen(color, 2, Qt::DashLine));
    painter.drawRect(outline);
    painter.restore();
}

QSizeF resized(QSizeF size, const FrameHandle& handle, QPointF moved, double least, double most) {
    const double width = size.width(), height = size.height();
    const QSizeF pulled(width + handle.across * moved.x(), height + handle.down * moved.y());
    const double longer = std::max(width, height);
    if (handle.across != 0 && handle.down != 0) { // as far as the pointer went along the diagonal
        const double times =
            (pulled.width() * width + pulled.height() * height) / (width * width + height * height);
        const double fewest = std::min(1.0, least / longer);
        return size * std::clamp(times, fewest, std::max(most / longer, fewest));
    }
    const auto within = [&](double length, double before) {
        return std::clamp(length, std::min(least, before), std::max(most, before));
    };
    return {within(pulled.width(), width), within(pulled.height(), height)};
}

QRectF resized(const QRectF& frame, const FrameHandle& handle, QSizeF size) {
    QRectF result(frame.topLeft(), size);
    if (handle.across < 0)
        result.moveRight(frame.right());
    if (handle.down < 0)
        result.moveBottom(frame.bottom());
    return result;
}

} // namespace de
