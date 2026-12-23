#pragma once

#include "core/model/properties.h"
#include "layout/layout_state.h"
#include "layout/paragraph_box.h"

#include <QColor>
#include <QPolygonF>
#include <QRectF>

class QPainter;

namespace de {

// The color that shading gives to what is behind text; not valid if it gives none. A pattern is shown as the
// even mix of its two colors.
QColor colorOf(const Shading& shading);

// Draw a box whose outer edges are at `rect`, in the unit of the painter, which may be scaled and moved but
// not turned. Edges are whole device pixels, so that parts of a box meet, and a border is as thick on each
// side: at least a pixel for each of its lines. Borders grow inwards, patterns count from the painter's
// origin. Shading that has no color draws nothing.
void fillBox(QPainter& painter, const QRectF& rect, const QColor& color);
void drawBorders(QPainter& painter, const QRectF& rect, const ParagraphBox& box);

// Draws a border of cells. It begins at the top left corner of its place, and is as thick as those of a box.
// One across reaches over the line at its right end.
void drawTableLine(QPainter& painter, const TableLine& line);

// Draws the lines from point to point. Line by line, with ends that fill the corners: Qt takes 60 times as
// long for one line with hundreds of corners.
void drawZigzag(QPainter& painter, const QPolygonF& points, const QColor& color, double thickness);

} // namespace de
