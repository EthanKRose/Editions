#include "layout/geometry.h"

#include <algorithm>
#include <memory>
#include <utility>

// Headers and footers: each is made a document of its own for a question.

namespace de {

namespace {

const Region& regionOf(const PageLayout& page, RegionKind kind) {
    return kind == RegionKind::Header ? page.header : kind == RegionKind::Footer ? page.footer : page.body;
}

} // namespace

std::optional<PageArea> Geometry::areaAt(std::size_t page, Point point) const {
    if (page >= state_.pages.size())
        return std::nullopt;
    const PageLayout& at = *state_.pages[page];
    const Rect& body = at.body.rect;
    const LayoutState::Role& role = state_.roles[page];
    PageArea result{RegionKind::Body, role.section, role.part};
    if (point.y < body.y)
        result.kind = RegionKind::Header;
    else if (point.y >= body.y + body.height)
        result.kind = RegionKind::Footer;
    if (const StoryId story = regionOf(at, result.kind).story; story != StoryId{})
        result.story = story;
    return result;
}

std::optional<Geometry::Alone> Geometry::aloneAt(std::size_t page, RegionKind kind, bool isWhole) const {
    const PageLayout& whole = *state_.pages[page];
    const Region& region = regionOf(whole, kind);
    const Ref<Story> story = state_.document.stories->find(region.story);
    if (kind == RegionKind::Body || !story)
        return std::nullopt;
    const Emu end = region.rect.y + region.rect.height;
    PageLayout only;
    only.width = whole.width;
    only.height = whole.height;
    only.body.rect = region.rect;
    const auto first = static_cast<std::uint32_t>(std::ranges::find(whole.cells, kind, &CellBox::region) -
                                                  whole.cells.begin());
    const auto moved = [first](std::uint32_t cell) { return cell == noCell ? noCell : cell - first; };
    for (CellBox cell : whole.cells)
        if (cell.region == kind) {
            cell.region = RegionKind::Body;
            cell.around = moved(cell.around);
            only.cells.push_back(cell);
        }
    for (PlacedFragment item : whole.items)
        if (item.region == kind) {
            item.region = RegionKind::Body;
            item.cell = moved(item.cell);
            if (!isWhole && region.isCut) {
                Fragment shown = *item.fragment;
                std::erase_if(shown.lines, [end, top = item.origin.y](const PlacedLine& line) {
                    return top + line.y >= end;
                });
                if (shown.lines.empty())
                    continue;
                item.fragment = std::make_shared<const Fragment>(std::move(shown));
            }
            only.items.push_back(std::move(item));
        }
    // If no text shows at all, there is no better place than one that is cut off.
    if (!isWhole && std::ranges::none_of(only.items, [](const PlacedFragment& item) {
            return item.fragment->content != nullptr;
        }))
        return aloneAt(page, kind, true);
    Alone result;
    result.page = page;
    result.end = end;
    result.state.document = state_.document;
    result.state.leaves = std::make_shared<const Leaves>(*story, state_.document.finalSection);
    const std::size_t count = result.state.leaves->all.size();
    result.state.pages = {std::make_shared<const PageLayout>(std::move(only))};
    result.state.reach = {{count, count, true}};
    result.state.roles.resize(1);
    return result;
}

std::optional<Geometry::Alone> Geometry::aloneWith(BlockId block, std::size_t page, bool isWhole) const {
    if (leafOf(block))
        return std::nullopt;
    for (const Ref<Story>& story : state_.document.stories->all()) {
        if (story->kind != StoryKind::Header && story->kind != StoryKind::Footer)
            continue;
        const Leaves leaves(*story, state_.document.finalSection);
        if (std::ranges::find(leaves.all, block, &Leaf::id) == leaves.all.end())
            continue;
        const RegionKind kind = story->kind == StoryKind::Header ? RegionKind::Header : RegionKind::Footer;
        const std::size_t count = state_.pages.size(), from = std::min(page, count - 1);
        for (std::size_t away = 0; away < count; ++away)
            for (const std::size_t each :
                 {from - away, from + away}) // one before the first is behind the last
                if (each < count && regionOf(*state_.pages[each], kind).story == story->id)
                    return aloneAt(each, kind, isWhole);
        break;
    }
    return std::nullopt;
}

} // namespace de
