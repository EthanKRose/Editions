#pragma once

#include "core/model/document.h"
#include "layout/fragment.h"
#include "layout/region.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace de {

// Everything that what is on a page depends on, besides the blocks from there on (docs/SPEC.md 7.9): where
// the page starts in the text, and what the pages before it leave behind. It names no index and no page, so
// that it can be found again in another version of the document.
struct Checkpoint {
    BlockId block;            // a paragraph or an opaque block at any depth; none: the end of the document
    std::uint32_t offset = 0; // where the first line begins, in the display text
    std::uint32_t linesBefore = 0; // lines of the paragraph on earlier pages
    std::uint32_t notesBefore = 0; // numbered notes before this place
    bool isAfterBreak = true;  // the start of the document, or behind a page or section break: space is kept
    Ref<SectionProps> section; // of the block; null at the end
};
bool operator==(const Checkpoint&, const Checkpoint&); // deep

// A fragment on the page.
struct PlacedFragment {
    Point origin; // its top left corner
    Ref<Fragment> fragment;
};
bool operator==(const PlacedFragment&, const PlacedFragment&); // deep

// One page. Immutable once shared.
struct PageLayout {
    Checkpoint start, end; // the end is the start of the next page
    Emu width = 0, height = 0;
    Region body;
    std::vector<PlacedFragment> items; // in reading order, from top to bottom
};
bool operator==(const PageLayout&, const PageLayout&); // deep

// The pages of one version of a document. Immutable; a copy shares the pages, and any thread may read it.
struct LayoutState {
    Document document;                  // the version that was laid out, which the pages belong to
    std::vector<Ref<PageLayout>> pages; // at least one
};
// Whether the pages are the same, deeply but for pages they share.
bool operator==(const LayoutState&, const LayoutState&);

} // namespace de
