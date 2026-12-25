#include "io/docx/property_readers.h"

namespace de {

void reportUnknownStyle(PropElement& element, const StyleId& id, StyleKind kind) {
    DocxReading& document = element.part().document;
    const auto found = document.styles.find(id);
    if (document.areStylesKnown && (found == document.styles.end() || found->second != kind))
        document.add(LossSeverity::Approximated, LossCode::MissingTarget,
                     std::string(element.element().name()) + " " + id);
}

std::string takeDate(PropElement& element) {
    const auto utc = element.take("dateUtc", dateUtcUri);
    // In the time zone of UTC the two are the same, which must not look like a time without a zone.
    const auto local = utc && element.peek("date") == utc ? element.take("date") : element.peek("date");
    return legalUtf8(utc ? *utc : local.value_or(""));
}

std::optional<Border> borderOf(PropElement& element) {
    const auto style = element.takeName("val", borderStyleNames);
    if (!style)
        return {};
    Border border;
    border.style = *style;
    if (const auto width = element.takeNumber("sz", 0, 255)) // up to 32 pt, which Word allows for no line
        border.eighthPoints = static_cast<std::uint32_t>(*width);
    border.space = element.takeLength("space", emuPerPoint, 0, 31 * emuPerPoint).value_or(0);
    border.color = element.takeColor("color").value_or(Color{});
    element.keepBesideTheme("color");
    return border;
}

void readShading(PropElement& element, std::optional<Shading>& shading) {
    const auto name = element.peek("val");
    if (!name)
        return;
    Shading result;
    bool isKnown = true;
    std::optional<std::uint32_t> percent;
    if (name->starts_with("pct") && name->size() > 3 && name->size() < 6 &&
        name->find_first_not_of("0123456789", 3) == std::string_view::npos)
        percent = static_cast<std::uint32_t>(std::stoul(std::string(name->substr(3))));
    if (percent && *percent <= 100) {
        result.pattern = ShadingPattern::Percent;
        result.percent = static_cast<std::uint8_t>(*percent);
    } else if (*name == "solid") {
        result.pattern = ShadingPattern::Solid;
    } else if (*name != "clear" && *name != "nil") {
        element.reportNearest("val"); // a pattern of lines: only what is behind it shows
        isKnown = false;
    }
    if (isKnown)
        element.take("val");
    result.color = element.takeColor("color").value_or(Color{});
    result.fill = element.takeColor("fill").value_or(Color{});
    element.keepBesideTheme("color");
    element.keepBesideTheme("fill", "Fill");
    shading = result;
}

} // namespace de
