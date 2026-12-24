#pragma once

#include <QString>

#include <optional>

namespace de {

// A number that a person has typed: digits, one minus sign before them, and one decimal sign, which may be a
// comma or a point. Nothing if it is anything else, nor for a comma before exactly three digits, which can
// separate thousands: so no number becomes another than was meant.
std::optional<double> numberFrom(const QString& text);

// With the decimal sign that is usual where the user lives, at most two places, and no zeros at the end.
QString numberText(double value);

} // namespace de
