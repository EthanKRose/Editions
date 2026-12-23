#pragma once

#include "layout/derived_data.h"
#include "layout/layout_state.h"
#include "layout/text_shaper.h"

namespace de {

// Lays out the body of a document from the start to the end, in time in proportion to its length.
//
// - It takes any document and always ends: each page has at least one line. Only a line that is alone on its
//   page can reach over the end of the body.
// - Rules for keeping together (SPEC 7.3): a page ends at the last place in it where that is allowed, or
//   where it is full if there is none. Not allowed are places behind a paragraph that is kept with the next,
//   in one whose lines are kept together, and in one with widow and orphan control behind its first line or
//   before its last one.
// - The space before a paragraph is left out at the top of a page, except at the start of the document and
//   behind a page or section break. The space behind it needs no room.
// - A page or column break in the text, a paragraph with a page break before, and each section start a new
//   page, whatever kind of start the section asks for, but never leave one empty.
// - What M2 shows in place of tables, images, notes and opaque content is in docs/plans/M2.md.
LayoutState layoutAll(const Document& document, const DerivedData& derived, TextShaper& shaper);

} // namespace de
