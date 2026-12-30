#include "layout/placed_floats.h"

#include <algorithm>
#include <map>
#include <tuple>

namespace de {

PlacedFloat floatAt(const InlineContent& content, const InlineItem& item, BlockId block,
                    const FloatFrame& frame) {
    PlacedFloat result;
    result.image = std::get<Ref<Image>>(item.object);
    result.rect = floatRect(*result.image, frame);
    result.from = {frame.column.x, frame.paragraph};
    result.id = {block, item.offset};
    const bool isInField = std::ranges::any_of(content.fields, [&item](const InlineField& field) {
        return field.begin <= item.offset && item.offset < field.end;
    });
    if (!isInField)
        result.at = Position{block, content.map.toModel(item.offset, Side::After)};
    return result;
}

void keepOnPage(PlacedFloat& placed, const PageLayout& page) {
    Rect& rect = placed.rect;
    rect.x = std::max<Emu>(std::min(rect.x, page.width - rect.width), 0);
    rect.y = std::max<Emu>(std::min(rect.y, page.height - rect.height), 0);
}

FloatStack stackOf(const PageLayout& page) {
    FloatStack result;
    result.all.reserve(page.floats.size());
    for (const PlacedFloat& each : page.floats)
        result.all.push_back(&each);
    const auto isBehind = [](const PlacedFloat* each) {
        return layoutOf(*each->image).wrap == WrapMode::Behind;
    };
    std::ranges::stable_sort(result.all, {}, [&isBehind](const PlacedFloat* each) {
        const bool isRunning = each->region == RegionKind::Header || each->region == RegionKind::Footer;
        return std::tuple(!isBehind(each), !isRunning, layoutOf(*each->image).stackOrder);
    });
    result.firstInFront = static_cast<std::size_t>(std::ranges::count_if(result.all, isBehind));
    return result;
}

// ---- The page being filled ----

void PageFloats::begin(const PageLayout& page, std::vector<std::pair<std::size_t, FloatId>> before) {
    page_ = {0, 0, page.width, page.height};
    body_ = page.body.rect;
    floats_.clear();
    before_ = std::move(before);
    ids_.clear();
    for (const auto& [leaf, id] : before_)
        ids_.insert(id);
    seen_ = 0;
    restarts_ = 0;
}

FloatFrame PageFloats::frame(const Rect& column, Emu paragraph) const {
    return {page_, body_, column, paragraph};
}

void PageFloats::add(PlacedFloat placed, std::size_t leaf) {
    ids_.insert(placed.id);
    floats_.push_back({std::move(placed), leaf});
}

namespace {

Exclusion exclusionOf(const PlacedFloat& placed) { return exclusionOf(*placed.image, placed.rect); }

} // namespace

std::vector<Exclusion> PageFloats::seenFrom(Point corner) const {
    std::vector<Exclusion> result;
    for (const Entry& each : floats_) {
        Exclusion next = exclusionOf(each.placed);
        next.rect.x -= corner.x;
        next.rect.y -= corner.y;
        if (next.rect.y + next.rect.height > 0)
            result.push_back(next);
    }
    return result;
}

std::vector<Exclusion> PageFloats::added() const {
    std::vector<Exclusion> result;
    for (std::size_t i = seen_; i < floats_.size(); ++i)
        result.push_back(exclusionOf(floats_[i].placed));
    return result;
}

void PageFloats::restart(std::size_t added) {
    floats_[seen_ + added].isPinned = true;
    ++restarts_;
    std::erase_if(floats_, [this](const Entry& each) {
        if (!each.isPinned)
            ids_.erase(each.placed.id);
        return !each.isPinned;
    });
    seen_ = floats_.size();
}

void PageFloats::putOn(PageLayout& page) const {
    for (const Entry& each : floats_)
        page.floats.push_back(each.placed);
    if (page.floats.size() < 2)
        return;
    std::map<BlockId, std::size_t> places; // of paragraphs on the page
    for (std::size_t i = 0; i < page.items.size(); ++i)
        places.emplace(page.items[i].fragment->block, i);
    std::ranges::stable_sort(page.floats, {}, [&](const PlacedFloat& each) {
        const auto found = places.find(each.id.block);
        return std::pair(found == places.end() ? page.items.size() : found->second, each.id.offset);
    });
}

std::vector<FloatId> PageFloats::from(std::size_t leaf, std::uint32_t offset) const {
    std::vector<std::pair<std::size_t, FloatId>> all = before_;
    for (const Entry& each : floats_)
        all.emplace_back(each.leaf, each.placed.id);
    std::erase_if(all, [&](const auto& each) {
        return std::pair(each.first, each.second.offset) < std::pair(leaf, offset);
    });
    std::ranges::sort(all);
    std::vector<FloatId> result;
    result.reserve(all.size());
    for (const auto& each : all)
        result.push_back(each.second);
    return result;
}

} // namespace de
