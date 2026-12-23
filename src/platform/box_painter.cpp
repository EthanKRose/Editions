#include "platform/box_painter.h"

#include <algorithm>

namespace de {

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

} // namespace de
