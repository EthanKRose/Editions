#include "platform/box_painter.h"

#include <QLineF>
#include <QList>
#include <QPainter>
#include <QPen>
#include <QPoint>
#include <QPointF>
#include <QPolygonF>
#include <QRect>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace de {

namespace {

QRect inPixels(const QTransform& transform, const QRectF& rect) {
    const QRectF exact = transform.mapRect(rect);
    const QPoint first(qRound(exact.left()), qRound(exact.top()));
    return {first, QPoint(qRound(exact.right()) - 1, qRound(exact.bottom()) - 1)};
}

// The units of a pattern are the width of the line. None for a line without gaps.
QList<qreal> patternOf(BorderStyle style) {
    switch (style) {
    case BorderStyle::Dotted:
        return {1, 1};
    case BorderStyle::Dashed:
        return {4, 2};
    case BorderStyle::DotDash:
        return {4, 2, 1, 2};
    case BorderStyle::DotDotDash:
        return {4, 2, 1, 2, 1, 2};
    default:
        return {};
    }
}

// Draws borders in device pixels.
class Borders {
public:
    Borders(QPainter& painter, const QTransform& device)
        : painter_(painter), origin_(device.map(QPointF())),
          scale_(std::sqrt(std::abs(device.determinant()))) {}

    int width(const Border& border) const {
        return std::max(1, qRound(toPoints(lineWidth(border)) * scale_));
    }
    // How far inside of this border the line with this number of another one ends where they meet, so that
    // the lines of both are nested. One that has no partner here ends at the last line.
    int inset(const Border& border, int line) const {
        return 2 * std::min(line, std::max(lineCount(border) - 1, 0)) * width(border);
    }
    // Of one line: a wave is higher than it is thick.
    int height(const Border& border) const {
        return (border.style == BorderStyle::Wave ? 3 : 1) * width(border);
    }
    int thickness(const Border& border) const {
        const int count = lineCount(border);
        return count == 0 ? 0 : inset(border, count - 1) + height(border);
    }

    // One line of a border, from its left or top end to the other one. `at` is its left or top edge.
    void draw(const Border& border, bool isAcross, int from, int to, int at) {
        if (from >= to)
            return;
        const int thick = width(border);
        const QColor color = border.color.automatic ? QColor(Qt::black) : QColor::fromRgb(border.color.rgb);
        const QList<qreal> pattern = patternOf(border.style);
        const auto rect = [&](int height) {
            return isAcross ? QRect(from, at, to - from, height) : QRect(at, from, height, to - from);
        };
        const auto point = [isAcross](double along, double across) {
            return isAcross ? QPointF(along, across) : QPointF(across, along);
        };
        const double start = isAcross ? origin_.x() : origin_.y();
        if (border.style != BorderStyle::Wave && pattern.isEmpty()) {
            painter_.fillRect(rect(thick), color);
            return;
        }
        painter_.save();
        painter_.setRenderHint(QPainter::Antialiasing, true);
        QPen pen(color, thick, Qt::SolidLine, Qt::FlatCap);
        if (border.style == BorderStyle::Wave) {
            painter_.setClipRect(rect(3 * thick), Qt::IntersectClip);
            const double step = 2.0 * thick;
            QPolygonF points;
            for (auto i = static_cast<long>(std::floor((from - start) / step));
                 start + step * (static_cast<double>(i) - 1) < to; ++i)
                points << point(start + step * static_cast<double>(i), at + (i % 2 != 0 ? 0.5 : 2.5) * thick);
            drawZigzag(painter_, points, color, thick);
        } else {
            const double period = std::accumulate(pattern.begin(), pattern.end(), 0.0);
            const double begun = std::fmod((from - start) / thick, period);
            pen.setDashPattern(pattern);
            pen.setDashOffset(begun);
            painter_.setPen(pen);
            const double middle = at + thick / 2.0;
            painter_.drawLine(QLineF(point(from, middle), point(to, middle)));
        }
        painter_.restore();
    }

private:
    QPainter& painter_;
    QPointF origin_;
    double scale_;
};

} // namespace

QColor colorOf(const Shading& shading) {
    const QColor fill = shading.fill.automatic ? QColor() : QColor::fromRgb(shading.fill.rgb);
    const QColor color = shading.color.automatic ? QColor(Qt::black) : QColor::fromRgb(shading.color.rgb);
    if (shading.pattern == ShadingPattern::Solid)
        return color;
    const int part = shading.pattern == ShadingPattern::Percent ? std::min<int>(shading.percent, 100) : 0;
    if (part == 0)
        return fill;
    const QColor ground = fill.isValid() ? fill : QColor(Qt::white);
    const auto mixed = [part](int a, int b) { return (a * part + b * (100 - part)) / 100; };
    return {mixed(color.red(), ground.red()), mixed(color.green(), ground.green()),
            mixed(color.blue(), ground.blue())};
}

void fillBox(QPainter& painter, const QRectF& rect, const QColor& color) {
    if (!color.isValid())
        return;
    const QTransform device = painter.deviceTransform();
    painter.save();
    painter.setTransform(device.inverted(), true);
    painter.fillRect(inPixels(device, rect), color);
    painter.restore();
}

void drawBorders(QPainter& painter, const QRectF& rect, const ParagraphBox& box) {
    const QTransform device = painter.deviceTransform();
    const QRect outer = inPixels(device, rect);
    const int left = outer.x(), top = outer.y(), right = left + outer.width(), bottom = top + outer.height();
    painter.save();
    painter.setTransform(device.inverted(), true);
    Borders lines(painter, device);
    // The lines of a corner are nested. One between two paragraphs only reaches to the sides, which go on.
    const auto fromLeft = [&](int i) {
        return box.goesOn ? lines.thickness(box.left) : lines.inset(box.left, i);
    };
    const auto fromRight = [&](int i) {
        return box.goesOn ? lines.thickness(box.right) : lines.inset(box.right, i);
    };
    const auto fromTop = [&](int i) { return box.goesOn ? 0 : lines.inset(box.top, i); };
    for (int i = 0; i < lineCount(box.top); ++i)
        lines.draw(box.top, true, left + fromLeft(i), right - fromRight(i),
                   top + 2 * i * lines.width(box.top));
    for (int i = 0; i < lineCount(box.bottom); ++i)
        lines.draw(box.bottom, true, left + lines.inset(box.left, i), right - lines.inset(box.right, i),
                   bottom - 2 * i * lines.width(box.bottom) - lines.height(box.bottom));
    for (int i = 0; i < lineCount(box.left); ++i)
        lines.draw(box.left, false, top + fromTop(i), bottom - lines.inset(box.bottom, i),
                   left + 2 * i * lines.width(box.left));
    for (int i = 0; i < lineCount(box.right); ++i)
        lines.draw(box.right, false, top + fromTop(i), bottom - lines.inset(box.bottom, i),
                   right - 2 * i * lines.width(box.right) - lines.height(box.right));
    painter.restore();
}

void drawTableLine(QPainter& painter, const TableLine& line) {
    const QTransform device = painter.deviceTransform();
    const QRect place = inPixels(device, QRectF(toPoints(line.rect.x), toPoints(line.rect.y),
                                                toPoints(line.rect.width), toPoints(line.rect.height)));
    painter.save();
    painter.setTransform(device.inverted(), true);
    Borders lines(painter, device);
    int from = place.y(), to = place.y() + place.height();
    if (line.isAcross) {
        from = place.x();
        to = place.x() + place.width();
        if (lineCount(line.corner) > 0) {
            const double corner = toPoints(line.rect.x + line.rect.width - thicknessOf(line.corner));
            to = qRound(device.map(QPointF(corner, 0)).x()) + lines.thickness(line.corner);
        }
    }
    for (int i = 0; i < lineCount(line.border); ++i)
        lines.draw(line.border, line.isAcross, from, to,
                   (line.isAcross ? place.y() : place.x()) + 2 * i * lines.width(line.border));
    painter.restore();
}

void drawZigzag(QPainter& painter, const QPolygonF& points, const QColor& color, double thickness) {
    QList<QLineF> lines;
    for (qsizetype i = 1; i < points.size(); ++i)
        lines.push_back({points[i - 1], points[i]});
    painter.save();
    painter.setPen(QPen(color, thickness, Qt::SolidLine, Qt::SquareCap));
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.drawLines(lines);
    painter.restore();
}

} // namespace de
