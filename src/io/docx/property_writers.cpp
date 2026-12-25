#include "io/docx/property_writers.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>

namespace de {

namespace {

// Those that the schema has (ST_Shd). Word refuses a file with another one.
constexpr std::array percents{5,  10, 12, 15, 20, 25, 30, 35, 37, 40, 45, 50,
                              55, 60, 62, 65, 70, 75, 80, 85, 87, 90, 95};

} // namespace

void writeOnOff(PropDraft& around, std::string_view name, bool isOn) {
    PropDraft& element = around.add(name);
    element.set();
    if (!isOn)
        element.attribute("val", "0");
}

std::string hexOf(const Color& color) {
    if (color.automatic)
        return "auto";
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string result;
    for (int shift = 20; shift >= 0; shift -= 4)
        result += digits[(color.rgb >> static_cast<unsigned>(shift)) & 15U];
    return result;
}

void writeBorder(const std::optional<Border>& border, PropDraft& around, std::string_view name) {
    if (!border)
        return;
    PropDraft& element = around.add(name);
    element.attribute("val", nameOf(border->style, borderStyleNames));
    element.attribute("sz", std::int64_t{border->eighthPoints});
    element.attribute("space", inUnits(border->space, emuPerPoint));
    if (!border->color.automatic)
        element.attribute("color", hexOf(border->color));
}

void writeShading(const std::optional<Shading>& shading, PropDraft& around, std::string_view name) {
    if (!shading)
        return;
    PropDraft& element = around.add(name);
    if (shading->pattern == ShadingPattern::Percent) {
        const int nearest = *std::ranges::min_element(
            percents, {}, [&](int percent) { return std::abs(percent - int{shading->percent}); });
        element.attribute("val", "pct" + std::to_string(nearest));
    } else {
        element.attribute("val", shading->pattern == ShadingPattern::Solid ? "solid" : "clear");
    }
    if (!shading->color.automatic)
        element.attribute("color", hexOf(shading->color));
    if (!shading->fill.automatic)
        element.attribute("fill", hexOf(shading->fill));
}

} // namespace de
