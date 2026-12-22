#pragma once

#include <cstdint>

namespace de {

// Length in English Metric Units, the unit of all document geometry. A plain value; 1 pt = 12700.
using Emu = std::int64_t;

inline constexpr Emu emuPerPoint = 12700;
inline constexpr Emu emuPerTwip = emuPerPoint / 20;

// Nearest EMU, halves away from zero. The caller ensures points is finite and the result fits in Emu.
constexpr Emu fromPoints(double points) {
    const double exact = points * static_cast<double>(emuPerPoint);
    Emu result = static_cast<Emu>(exact); // truncates toward zero
    const double rest = exact - static_cast<double>(result);
    if (rest >= 0.5)
        ++result;
    else if (rest <= -0.5)
        --result;
    return result;
}

// Exact conversion from twips (1/20 pt), the common .docx unit. The caller ensures the result fits.
constexpr Emu fromTwips(std::int64_t twips) { return twips * emuPerTwip; }

// Points for display and for APIs that take them.
constexpr double toPoints(Emu length) {
    return static_cast<double>(length) / static_cast<double>(emuPerPoint);
}

} // namespace de
