// The part of PageCanvas that marks what the find bar has found.
#include "app/found_text.h"
#include "app/page_canvas.h"
#include "app/selection_ends.h"
#include "layout/leaves.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace de {

namespace {

// shortcut: a page shows no more marks than this, raise it if a page can ever have more words.
constexpr std::size_t mostMarks = 2000;

// A state with nothing but this part of a paragraph, on one page that is not the last. A question about it
// takes no time for the rest of the document, and it is the same for the body, headers and footers.
LayoutState onlyItem(const LayoutState& state, const PageLayout& page, const PlacedFragment& item,
                     const Leaf& leaf) {
    PageLayout only;
    only.width = page.width;
    only.height = page.height;
    only.body.rect = page.body.rect;
    only.end.block = item.fragment->block;
    only.items = {item};
    only.items.front().region = RegionKind::Body;
    only.items.front().cell = noCell;
    Leaves leaves;
    leaves.all = {leaf};
    LayoutState result;
    result.document = state.document;
    result.leaves = std::make_shared<const Leaves>(std::move(leaves));
    result.pages = {std::make_shared<const PageLayout>(std::move(only))};
    result.reach.resize(1);
    result.roles.resize(1);
    return result;
}

// The leaves of the body that can be on the page.
std::span<const Leaf> leavesOn(const LayoutState& state, std::size_t page) {
    const std::vector<Leaf>& all = state.leaves->all;
    const std::size_t first = page > 0 ? state.reach[page - 1].end : 0, end = state.reach[page].end;
    const LeafRow* row = state.leaves->rowOf(end); // it can be on the next page too
    return std::span(all).subspan(first, std::min(row ? row->end : end + 1, all.size()) - first);
}

} // namespace

void PageCanvas::setMatches(std::shared_ptr<const FoundText> matches) {
    if (matches == matches_)
        return;
    matches_ = std::move(matches);
    marks_.clear();
    viewport()->update();
}

bool PageCanvas::selectMatch(const TextMatch& match) {
    endComposition();
    const Selection before = session_.editor().selection();
    const Caret caretBefore = caret();
    select(match.from, {match.to, Affinity::Before});
    const auto isShown = [&] { return caretRect_ && session_.editor().selection().head == match.to; };
    if (isShown())
        return true;
    // In a header or note, perhaps of a page that is not laid out yet.
    session_.layout().ensurePage(std::numeric_limits<std::size_t>::max());
    showCaret(true);
    if (isShown())
        return true;
    select(before.anchor, caretBefore, false);
    return false;
}

std::size_t PageCanvas::markedCount() {
    std::size_t result = 0;
    const auto [first, last] = visiblePages();
    for (std::size_t page = first; page < last; ++page)
        result += marksOn(page).size();
    return result;
}

// What has changed since the search is not marked until the next one is done.
const std::vector<PageRect>& PageCanvas::marksOn(std::size_t index) {
    static const std::vector<PageRect> none;
    const LayoutState &now = session_.layout().state(), &before = session_.layout().lastComplete();
    const LayoutState& state = index < now.pages.size() ? now : before; // see selectedRects()
    if (!matches_ || index >= state.pages.size() || session_.layout().pages()[index] != state.pages[index])
        return none;
    const Ref<PageLayout>& page = state.pages[index];
    if (const auto known = marks_.find(index); known != marks_.end() && known->second.page == page)
        return known->second.rects;

    Marks& marks = marks_[index] = {page, {}};
    const auto leavesOf = [&state](const Region& region) {
        const Ref<Story> story =
            region.story == StoryId{} ? nullptr : state.document.stories->find(region.story);
        return story ? Leaves(*story, state.document.finalSection) : Leaves();
    };
    const Leaves header = leavesOf(page->header), footer = leavesOf(page->footer);
    for (const PlacedFragment& item : page->items) {
        const Fragment& fragment = *item.fragment;
        const auto place = matches_->places.find(fragment.block);
        if (item.isRepeated || !fragment.content || place == matches_->places.end())
            continue;
        const bool isBody = item.region == RegionKind::Body, isHeader = item.region == RegionKind::Header;
        const bool isNote = item.region == RegionKind::Note;
        Leaves note;
        if (isNote)
            if (const Ref<Story> story = noteAround(state.document, fragment.block))
                note = Leaves(*story, state.document.finalSection);
        const std::span<const Leaf> leaves = isBody     ? leavesOn(state, index)
                                             : isHeader ? header.all
                                             : isNote   ? note.all
                                                        : footer.all;
        const auto leaf = std::ranges::find(leaves, fragment.block, &Leaf::id);
        if (leaf == leaves.end() || !leaf->paragraph || *leaf->paragraph != place->second.paragraph)
            continue;
        const LayoutState only = onlyItem(state, *page, item, *leaf);
        const Rect& region = isHeader ? page->header.rect : page->footer.rect;
        // A long paragraph can be on many pages.
        const std::span<const TextMatch> all = matches_->in(place->second);
        const std::uint32_t begin = fragment.lines.front().line->begin, end = fragment.lines.back().line->end;
        const auto shown = [&](const Position& at) { return fragment.content->map.toDisplay(at.offset); };
        const auto first =
            std::ranges::partition_point(all, [&](const TextMatch& each) { return shown(each.to) <= begin; });
        for (auto each = first; each != all.end() && shown(each->from) < end; ++each)
            for (PageRect rect : Geometry(only).selectionRects({each->from, each->to})) {
                if (marks.rects.size() >= mostMarks)
                    return marks.rects;
                rect.page = index;
                if (isBody || isNote || rect.rect.y < region.y + region.height) // or else it is cut off
                    marks.rects.push_back(rect);
            }
    }
    return marks.rects;
}

// The one that is selected has the color of the selection.
void PageCanvas::drawMatches(QPainter& painter, std::size_t page) {
    std::vector<PageRect> rects = marksOn(page);
    std::erase_if(rects, [this](const PageRect& each) {
        return std::ranges::find(selected_, each) != selected_.end();
    });
    shade(painter, page, rects, highlightColor(Highlight::Yellow));
}

} // namespace de
