#include "layout/paragraph_box.h"

#include "layout/line_breaker.h"

#include <algorithm>
#include <optional>

namespace de {

namespace {

// Two borders without a style are the same, whatever else they say.
Border shown(const std::optional<Border>& border) {
    return border && border->style != BorderStyle::None ? *border : Border{};
}

bool isVisible(const Shading& shading) {
    return !shading.fill.automatic || shading.pattern == ShadingPattern::Solid ||
           (shading.pattern == ShadingPattern::Percent && shading.percent > 0);
}

} // namespace

bool hasBox(const ParagraphProps& props) {
    const auto isShown = [](const std::optional<Border>& border) { return shown(border) != Border{}; };
    // One between paragraphs shows only where two of them share a box, and it makes one.
    return isShown(props.borderTop) || isShown(props.borderBottom) || isShown(props.borderStart) ||
           isShown(props.borderEnd) || isShown(props.borderBetween) ||
           (props.shading && isVisible(*props.shading));
}

bool isOneBox(const ParagraphProps& above, const ParagraphProps& below, Emu width) {
    return hasBox(above) && hasBox(below) &&
           above.rightToLeft.value_or(false) == below.rightToLeft.value_or(false) &&
           shown(above.borderTop) == shown(below.borderTop) &&
           shown(above.borderBottom) == shown(below.borderBottom) &&
           shown(above.borderStart) == shown(below.borderStart) &&
           shown(above.borderEnd) == shown(below.borderEnd) &&
           shown(above.borderBetween) == shown(below.borderBetween) &&
           textEdges(above, width) == textEdges(below, width);
}

ParagraphBox sidesOf(const ParagraphProps& props, Emu width) {
    const Border start = shown(props.borderStart), end = shown(props.borderEnd);
    const TextEdges edges = textEdges(props, width);
    const Emu from = edges.start - roomOf(start), to = edges.end + roomOf(end);
    const bool isRight = props.rightToLeft.value_or(false);
    ParagraphBox box;
    box.rect = {isRight ? limited(width) - to : from, 0, to - from, 0};
    box.left = isRight ? end : start;
    box.right = isRight ? start : end;
    return box;
}

Emu lineWidth(const Border& border) {
    return border.style == BorderStyle::None
               ? 0
               : static_cast<Emu>(std::clamp<std::uint32_t>(border.eighthPoints, 2, 96)) * emuPerPoint / 8;
}

int lineCount(const Border& border) {
    switch (border.style) {
    case BorderStyle::None:
        return 0;
    case BorderStyle::Double:
        return 2;
    case BorderStyle::Triple:
        return 3;
    default:
        return 1;
    }
}

Emu thicknessOf(const Border& border) {
    const int parts = border.style == BorderStyle::Wave ? 3 : 2 * lineCount(border) - 1;
    return border.style == BorderStyle::None ? 0 : parts * lineWidth(border);
}

Emu roomOf(const Border& border) {
    return border.style == BorderStyle::None
               ? 0
               : thicknessOf(border) + std::clamp<Emu>(border.space, 0, fromPoints(31));
}

} // namespace de
