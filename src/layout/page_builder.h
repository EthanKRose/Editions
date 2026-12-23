#pragma once

#include "layout/derived_data.h"
#include "layout/flow_cache.h"
#include "layout/layout_state.h"
#include "layout/text_shaper.h"

#include <cstddef>
#include <memory>

namespace de {

// Lays out the body of one version of a document, a leaf at a time, and takes from `base`, the pages of any
// earlier version or of none, what is still right (docs/SPEC.md 7.9). The result is always what layout from
// nothing gives for the same document and derived data.
//
// Comparing the versions takes a walk over the blocks of the document. Layout then starts with the first page
// that had a say from a leaf that is new or changed. It stops at the first page start behind the last such
// leaf that `base` has too, and takes the pages from there on. If `base` is not complete, it goes on behind
// them. A leaf counts as changed by what it shows: a new list label or field value is a change, a new list
// elsewhere is not. A new style sheet or default tab stop changes all.
//
// Create, use and destroy a job on the thread of its cache. It holds all else that it needs, so a job may be
// given up after any step; its state is then a base like any other.
//
// - It takes any document and always ends: each page has at least one line. Only a line that is alone on its
//   page can reach over the end of the body.
// - Rules for keeping together (SPEC 7.3): a page ends at the last place in it where that is allowed, or
//   where it is full if there is none. Not allowed are places behind a paragraph that is kept with the next,
//   in one whose lines are kept together, and in one with widow and orphan control behind its first line or
//   before its last one.
// - A paragraph of which all is hidden, its mark too, is on no page, and the ones around it are neighbours.
// If
//   the document has no other paragraph, the last one shows as an empty line, for the caret.
// - Borders take room above and below the text, and stand outside of it at the sides. The last line of a box
//   takes the border below it to the next page if there is no room for both. See paragraph_box.h.
// - The space before a paragraph is left out at the top of a page, except at the start of the document and
//   behind a page or section break. The space behind it needs no room.
// - A page or column break in the text, a paragraph with a page break before, and each section start a new
//   page, whatever kind of start the section asks for, but never leave one empty.
// - What M2 shows in place of tables, images, notes and opaque content is in docs/plans/M2.md.
class LayoutJob {
public:
    // The cache must outlive the job.
    LayoutJob(const LayoutState& base, Document document, DerivedData derived, FlowCache& cache);
    ~LayoutJob();
    LayoutJob(const LayoutJob&) = delete;
    LayoutJob(LayoutJob&&) = delete;
    LayoutJob& operator=(const LayoutJob&) = delete;
    LayoutJob& operator=(LayoutJob&&) = delete;

    // Places one more leaf, or what fits of it on the page. False when all is done.
    bool step();
    // The pages that are finished. Valid until the next step: copy it for anyone who keeps it.
    const LayoutState& state() const;
    // The first leaf that is new or shows something else than in `base`, or the number of leaves.
    std::size_t firstChange() const;

private:
    class Builder;
    std::unique_ptr<Builder> builder_;
};

// All pages of a document from nothing, in time in proportion to its length.
LayoutState layoutAll(const Document& document, const DerivedData& derived, TextShaper& shaper);

} // namespace de
