#pragma once

#include "core/model/inline.h"

#include <QRect>
#include <QRectF>

class QPainter;

namespace de {

class ImageSource;

// Pictures and what stands for them, for PagePainter. All places are in points on the page.

// The whole pixels that a box takes, which is given in pixels itself; at least one each way. It is one rule
// for all, so that a picture covers the grey box before it, and what is painted again ends where that does.
// An edge between two pixels goes to the greater one, even if the box was computed a little differently.
QRect pixelsOf(const QRectF& box);

// `pixel` is the size of one of the device.
void drawGreyBox(QPainter& painter, const QRectF& box, double pixel);

// The picture with its crop in this place, sharp if it comes in the size that is asked for. A grey box if
// there is no source or the picture is not there yet, and one with a sign if it cannot be shown.
void drawImage(QPainter& painter, const QRectF& box, const Image& image, ImageSource* source, double pixel);

} // namespace de
