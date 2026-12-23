#pragma once

#include "core/model/properties.h"
#include "support/layout.h"

#include <cstdint>

namespace de::test {

// Border and shading: a line at each side, 2 points thick and 3 from the text, so that it takes 5.
inline Border line(BorderStyle style = BorderStyle::Single) { return {style, 16, pt(3), {}}; }
inline ParagraphProps boxed(ParagraphProps props = {}) {
    props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = line();
    return props;
}
inline Shading filled(std::uint32_t rgb = 0xFFFF00) { return {ShadingPattern::Clear, 0, {}, {false, rgb}}; }

} // namespace de::test
