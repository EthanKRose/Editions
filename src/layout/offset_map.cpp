#include "layout/offset_map.h"

#include "core/text/graphemes.h"

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace de {

OffsetMap::OffsetMap(std::u16string_view model) {
    constexpr char16_t firstMark = 0x300; // nothing below joins its neighbour, but for CR and LF
    for (std::size_t at = 0; at < model.size();) {
        if (model[at] < firstMark && model[at] != u'\r' &&
            (at + 1 == model.size() || model[at + 1] < firstMark)) {
            ++at;
            continue;
        }
        // From a boundary on, the text before it does not count. Without it, a row of flags takes linear
        // time.
        const std::size_t next = at + nextGrapheme(model.substr(at), 0);
        if (next - at > 1)
            clusters_.push_back({static_cast<std::uint32_t>(at), static_cast<std::uint32_t>(next)});
        at = next;
    }
}

void OffsetMap::append(std::uint32_t model, std::uint32_t display) {
    if (model == 0)
        return;
    const auto isOneKind = [&](Part begin) { // the last part and this one
        const std::uint32_t length = end_.display - begin.display;
        return (length == 0 && display == 0) || (length == end_.model - begin.model && display == model);
    };
    if (parts_.empty() || !isOneKind(parts_.back()))
        parts_.push_back(end_);
    end_.model += model;
    end_.display += display;
}

OffsetMap::Part OffsetMap::endOf(std::size_t part) const {
    return part + 1 < parts_.size() ? parts_[part + 1] : end_;
}

const OffsetMap::Cluster* OffsetMap::clusterAround(std::uint32_t model) const {
    const auto behind = std::ranges::lower_bound(clusters_, model, {}, &Cluster::begin);
    if (behind == clusters_.begin() || std::prev(behind)->end <= model)
        return nullptr;
    return &*std::prev(behind);
}

std::uint32_t OffsetMap::toDisplay(std::uint32_t model) const {
    if (model >= end_.model)
        return end_.display;
    const auto next = std::ranges::upper_bound(parts_, model, {}, &Part::model);
    const auto part = static_cast<std::size_t>(next - parts_.begin()) - 1;
    // Of a field, only the offset before it comes here.
    return std::min(parts_[part].display + (model - parts_[part].model), endOf(part).display);
}

std::uint32_t OffsetMap::toModel(std::uint32_t display, Side side) const {
    display = std::min(display, end_.display);
    const auto isPlain = [this](std::size_t part) {
        const Part end = endOf(part);
        return end.model - parts_[part].model == end.display - parts_[part].display;
    };
    if (side == Side::Before) {
        // The first offset that is not shown before the place, and the first stop from there on.
        std::uint32_t first = 0;
        const auto next = std::ranges::lower_bound(parts_, display, {}, &Part::display);
        if (next != parts_.begin()) {
            const auto part = static_cast<std::size_t>(next - parts_.begin()) - 1; // begins before the place
            first = isPlain(part) ? parts_[part].model + (display - parts_[part].display) : endOf(part).model;
        }
        const Cluster* cluster = clusterAround(first);
        const std::uint32_t stop = cluster ? cluster->end : first;
        if (toDisplay(stop) == display)
            return stop;
        // No stop is there: the last one before.
        const Cluster* before = clusterAround(first - 1);
        return before ? before->begin : first - 1;
    }
    // The last offset that is not shown behind the place, and the last stop up to there.
    std::uint32_t last = end_.model;
    if (display < end_.display) {
        const auto next = std::ranges::upper_bound(parts_, display, {}, &Part::display);
        const auto part = static_cast<std::size_t>(next - parts_.begin()) - 1; // ends behind the place
        last = parts_[part].model + (isPlain(part) ? display - parts_[part].display : 0);
    }
    const Cluster* cluster = clusterAround(last);
    const std::uint32_t stop = cluster ? cluster->begin : last;
    if (toDisplay(stop) == display)
        return stop;
    const Cluster* behind = clusterAround(last + 1);
    return behind ? behind->end : last + 1;
}

} // namespace de
