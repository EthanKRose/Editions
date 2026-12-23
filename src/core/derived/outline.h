#pragma once

#include "core/derived/field_values.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/nodes.h"
#include "core/style/resolver.h"

#include <cstdint>
#include <string>
#include <vector>

namespace de {

class HiddenRuns; // visible_text.h

// One heading, for a navigation pane. A plain value.
struct OutlineEntry {
    Position place;          // its start
    std::uint32_t level = 0; // 0 to 8, as ParagraphProps::outlineLevel
    std::u16string text;     // as headingText() gives it

    friend bool operator==(const OutlineEntry&, const OutlineEntry&) = default;
};

// The headings of the body in reading order: all paragraphs with an outline level, also in tables and content
// controls, but not those in contents lists, and none without visible text. Fields show their values if they
// are given, or else their saved results.
std::vector<OutlineEntry> computeOutline(const Document& document, const FieldValues& values = {});

// What a reader sees of a heading, in one line: a space stands for each line break and tab. Without hidden
// and tracked deleted text and without objects such as pictures. Empty if there is nothing but spaces.
// `hidden` is of the same version of the document, and `place` where the paragraph is in a table.
std::u16string headingText(const Paragraph& paragraph, const TablePlace& place, const FieldValues& values,
                           HiddenRuns& hidden);

// Whether the reader of the outline and of contents lists gets to see what is in this row or cell, which is
// not marked as deleted, or in this list, which is no contents list.
bool hasHeadings(const Row& row);
bool hasHeadings(const Cell& cell);
bool hasHeadings(const FieldBlock& block);

} // namespace de
