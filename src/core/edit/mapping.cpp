#include "core/edit/mapping.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <utility>

namespace de {

void Mapping::Replaced::apply(Mapped& mapped, Gravity gravity) const {
    Position& pos = mapped.pos;
    const std::uint32_t to = from + oldLength;
    if (pos.block != block || pos.offset < from)
        return;
    const bool inside = pos.offset > from && pos.offset < to;
    if (pos.offset > to)
        pos.offset = pos.offset - oldLength + newLength;
    else if (inside || oldLength == 0)
        pos.offset = gravity == Gravity::Before ? from : from + newLength;
    else if (pos.offset == to)
        pos.offset = from + newLength;
    mapped.deleted = mapped.deleted || inside;
}

Mapping::Replaced Mapping::Replaced::inverted() const { return {block, from, newLength, oldLength}; }

void Mapping::Split::apply(Mapped& mapped, Gravity gravity) const {
    Position& pos = mapped.pos;
    if (pos.block == block && (pos.offset > offset || (pos.offset == offset && gravity == Gravity::After)))
        pos = {newId, pos.offset - offset};
}

Mapping::Joined Mapping::Split::inverted() const { return {block, offset, newId}; }

void Mapping::Joined::apply(Mapped& mapped, Gravity /*a join separates nothing*/) const {
    if (mapped.pos.block == second)
        mapped.pos = {first, length + mapped.pos.offset};
}

Mapping::Split Mapping::Joined::inverted() const { return {first, length, second}; }

void Mapping::Rebuilt::apply(Mapped& mapped, Gravity /*nothing was inserted at a position*/) const {
    Position& pos = mapped.pos;
    const auto gone = std::ranges::lower_bound(removed->blocks, pos.block, {}, &OneSided::Entry::block);
    if (gone != removed->blocks.end() && gone->block == pos.block) {
        mapped = {removed->fallbacks[gone->group], true};
        return;
    }
    const auto found = std::ranges::lower_bound(resized, pos.block, {}, &Resized::block);
    if (found == resized.end() || found->block != pos.block || pos.offset <= found->newLength)
        return;
    mapped.deleted = mapped.deleted || pos.offset < found->oldLength;
    pos.offset = found->newLength;
}

Mapping::Rebuilt Mapping::Rebuilt::inverted() const {
    Rebuilt result{added, removed, resized};
    for (Resized& each : result.resized)
        std::swap(each.oldLength, each.newLength);
    return result;
}

Mapping Mapping::replaced(BlockId block, std::uint32_t from, std::uint32_t oldLength,
                          std::uint32_t newLength) {
    return Mapping(Replaced{block, from, oldLength, newLength});
}

Mapping Mapping::split(BlockId block, std::uint32_t offset, BlockId newId) {
    return Mapping(Split{block, offset, newId});
}

Mapping Mapping::joined(BlockId first, std::uint32_t length, BlockId second) {
    return Mapping(Joined{first, length, second});
}

Mapping Mapping::rebuilt(OneSided removed, OneSided added, std::vector<Resized> resized) {
    return Mapping(Rebuilt{std::make_shared<const OneSided>(std::move(removed)),
                           std::make_shared<const OneSided>(std::move(added)), std::move(resized)});
}

Mapped Mapping::map(Position position, Gravity gravity) const {
    Mapped result{position, false};
    for (const Change& change : changes_)
        std::visit([&](const auto& each) { each.apply(result, gravity); }, change);
    return result;
}

Mapping Mapping::inverted() const {
    Mapping result;
    result.changes_.reserve(changes_.size());
    std::transform(changes_.rbegin(), changes_.rend(), std::back_inserter(result.changes_),
                   [](const Change& change) {
                       return std::visit([](const auto& each) { return Change(each.inverted()); }, change);
                   });
    return result;
}

void Mapping::append(const Mapping& next) {
    const std::size_t count = next.changes_.size(); // fixed first, because `next` may be this mapping
    for (std::size_t i = 0; i < count; ++i)
        changes_.push_back(next.changes_[i]);
}

} // namespace de
