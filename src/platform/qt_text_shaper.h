#pragma once

#include "layout/text_shaper.h"

#include <memory>

namespace de {

// A shaper that uses Qt and the fonts Qt knows: those of the system and those added to QFontDatabase. Needs a
// QGuiApplication. The caller owns it and keeps it on the thread that created it.
std::unique_ptr<TextShaper> makeQtTextShaper();

} // namespace de
