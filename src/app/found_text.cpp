#include "app/found_text.h"

#include "layout/leaves.h"

#include <algorithm>

namespace de {

FoundText::FoundText(const Document& document, const TextQuery& query, const std::function<bool()>& goesOn)
    : all(findAll(document, query, goesOn).value_or(std::vector<TextMatch>{})) {
    for (std::size_t i = 0; i < all.size(); ++i) {
        Place& place = places.try_emplace(all[i].from.block, Place{{}, i, 0}).first->second;
        ++place.count;
    }
    if (all.empty())
        return;
    for (const Ref<Story>& story : document.stories->all()) {
        if (story->kind != StoryKind::Body && story->kind != StoryKind::Header &&
            story->kind != StoryKind::Footer)
            continue;
        const Leaves leaves(*story, document.finalSection);
        for (const Leaf& leaf : leaves.all)
            if (const auto found = places.find(leaf.id()); leaf.paragraph && found != places.end())
                found->second.paragraph = *leaf.paragraph;
    }
}

std::optional<std::size_t> FoundText::indexOf(const Selection& selection) const {
    const auto place = places.find(selection.head.block);
    if (place == places.end() || selection.anchor.block != selection.head.block)
        return std::nullopt;
    const auto [from, to] = std::minmax(selection.anchor.offset, selection.head.offset);
    const std::span<const TextMatch> matches = in(place->second);
    const auto found =
        std::ranges::lower_bound(matches, from, {}, [](const TextMatch& each) { return each.from.offset; });
    if (found == matches.end() || found->from.offset != from || found->to.offset != to)
        return std::nullopt;
    return place->second.first + static_cast<std::size_t>(found - matches.begin());
}

} // namespace de
