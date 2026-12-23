#pragma once

#include "layout/text_shaper.h"

#include <cstdint>
#include <memory>

namespace de {

// How the clusters of a text are measured. The results are the same; the tests compare them.
enum class Measuring : std::uint8_t {
    Automatic,   // simple left-to-right text many clusters at a time, the rest one by one
    EachCluster, // always one by one
};

// A shaper that uses Qt and the fonts Qt knows: those of the system and those added to QFontDatabase. Needs a
// QGuiApplication. The caller owns it and keeps it on the thread that created it.
std::unique_ptr<TextShaper> makeQtTextShaper(Measuring measuring = Measuring::Automatic);

} // namespace de
