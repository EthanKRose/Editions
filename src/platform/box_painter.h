#pragma once

#include "core/model/properties.h"

#include <QColor>

namespace de {

// The color that shading gives to what is behind text; not valid if it gives none. A pattern is shown as the
// even mix of its two colors.
QColor colorOf(const Shading& shading);

} // namespace de
