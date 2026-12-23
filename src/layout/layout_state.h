#pragma once

#include "core/model/document.h"
#include "layout/derived_data.h"
#include "layout/fragment.h"
#include "layout/leaves.h"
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
    bool isInBox = false;          // the box of the paragraph before goes on in the one that begins here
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
    std::vector<PlacedFragment> items; // in reading order, from top to bottom; without hidden paragraphs
};
bool operator==(const PageLayout&, const PageLayout&); // deep

// The pages of one version of a document, from the first one on: all of them, or as far as a LayoutJob has
// got. Immutable; a copy shares the pages, and any thread may read it.
struct LayoutState {
    // How far a page goes, as indexes in `leaves`; one behind the last means the end of the document.
    struct Reach {
        std::size_t end = 0;  // the leaf at its end, in which the next page begins
        std::size_t seen = 0; // the last leaf that had a say in where it ends: not before `end`
        bool hasText = false; // whether a paragraph is on it that is not hidden (see page_builder.h)
        bool operator==(const Reach&) const = default;
    };

    Document document; // the version that was laid out
    DerivedData derived;
    Ref<Leaves> leaves = emptyOf<Leaves>(); // of the document
    std::vector<Ref<PageLayout>> pages;
    std::vector<Reach> reach; // of each page

    bool isComplete() const { return !pages.empty() && pages.back()->end.block == BlockId{}; }
};
// Whether the pages are the same, deeply but for pages they share.
bool operator==(const LayoutState&, const LayoutState&);

} // namespace de
