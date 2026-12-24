#pragma once

#include <QCursor>
#include <QPointF>
#include <QRectF>
#include <QSizeF>

#include <optional>

class QColor;
class QPainter;

namespace de {

// The frame around a selected picture, with its eight handles. Plain values, in logical pixels of the view.

// By the sides that it moves: -1 the left or upper one, 1 the right or lower one, 0 none of the two.
struct FrameHandle {
    int across = 0, down = 0;
    bool operator==(const FrameHandle&) const = default;
};

// The one at this place, if there is one. Around a picture that is very small they stand farther out, so that
// each can be hit.
std::optional<FrameHandle> handleAt(const QRectF& frame, QPointF at);
Qt::CursorShape cursorOf(const FrameHandle& handle);
void drawImageFrame(QPainter& painter, const QRectF& frame, const QColor& color);
// While a handle is dragged: where the picture would end.
void drawOutline(QPainter& painter, const QRectF& outline, const QColor& color);

// The size after a handle was moved. The corners keep the proportions, the sides do not. Not below `least`,
// unless it was, nor above `most`.
QSizeF resized(QSizeF size, const FrameHandle& handle, QPointF moved, double least, double most);
// The frame in this size, with the sides that the handle does not move where they were.
QRectF resized(const QRectF& frame, const FrameHandle& handle, QSizeF size);

} // namespace de
