#pragma once

#include "core/model/ids.h"
#include "core/model/properties.h"
#include "layout/inline_content.h"
#include "layout/line_breaker.h"
#include "layout/paragraph_box.h"

#include <optional>
#include <vector>

namespace de {

struct PlacedLine {
    Emu y = 0; // its top, from the top of the fragment
    Ref<Line> line;
};
bool operator==(const PlacedLine&, const PlacedLine&); // deep

// The part of a paragraph, or of the box that stands for an opaque block, that is on one page. Immutable; any
// thread may read it.
//
// Which text it has is said by the first and the last line. The box is one line with an object as wide as the
// region, whose glyphs are its label; then `props` and `content` are null.
struct Fragment {
    BlockId block;
    Ref<ParagraphProps> props;            // resolved; for shading and bar tabs
    Ref<InlineContent> content;           // what the offsets of the lines refer to, and the looks of the text
    std::vector<PlacedLine> lines;        // at least one; the next one begins where one ends
    Ref<RunProps> labelLook = {};         // resolved, of the list label; null without one
    std::optional<ParagraphBox> box = {}; // if it has borders or shading
};
bool operator==(const Fragment&, const Fragment&); // deep

} // namespace de
