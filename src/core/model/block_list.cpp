#include "core/model/block_list.h"

#include "core/model/nodes.h"

#include <algorithm>
#include <cassert>
#include <memory>
#include <utility>

namespace de {

namespace {

BlockList::Entry entryOf(const Block& block) { return {blockId(block), block}; }

// The entries in as few chunks as possible, all about equally long.
std::vector<BlockList::Chunk> cut(const BlockList::Chunk& entries) {
    std::vector<BlockList::Chunk> pieces;
    const std::size_t count = (entries.size() + BlockList::maxChunk - 1) / BlockList::maxChunk;
    pieces.reserve(count);
    auto from = entries.begin();
    for (std::size_t left = count; left > 0; --left) {
        const auto remaining = static_cast<std::size_t>(entries.end() - from);
        const auto to = from + static_cast<std::ptrdiff_t>((remaining + left - 1) / left);
        pieces.emplace_back(from, to);
        from = to;
    }
    return pieces;
}

bool fitTogether(const BlockList::Chunk& a, const BlockList::Chunk& b) {
    return a.size() + b.size() <= BlockList::maxChunk;
}

} // namespace

BlockId blockId(const Block& block) {
    return std::visit([](const auto& node) { return node ? node->id : BlockId{}; }, block);
}

bool sameNode(const Block& a, const Block& b) {
    return a.index() == b.index() &&
           std::visit([&b](const auto& node) { return node == std::get<std::decay_t<decltype(node)>>(b); },
                      a);
}

BlockList::BlockList(std::span<const Block> blocks) { *this = splice(0, 0, blocks); }

std::size_t BlockList::size() const {
    std::size_t total = 0;
    for (const Ref<Chunk>& chunk : chunks_)
        total += chunk->size();
    return total;
}

BlockList::Spot BlockList::locate(std::size_t index) const {
    std::size_t chunk = 0;
    while (chunk < chunks_.size() && index >= chunks_[chunk]->size())
        index -= chunks_[chunk++]->size();
    return {chunk, index};
}

const Block& BlockList::at(std::size_t index) const {
    const Spot spot = locate(index);
    assert(spot.chunk < chunks_.size());
    return (*chunks_[spot.chunk])[spot.offset].block;
}

const Block& BlockList::front() const {
    assert(!empty());
    return chunks_.front()->front().block;
}

const Block& BlockList::back() const {
    assert(!empty());
    return chunks_.back()->back().block;
}

const Block* BlockList::find(BlockId id) const {
    for (const Ref<Chunk>& chunk : chunks_)
        for (const Entry& entry : *chunk)
            if (entry.id == id)
                return &entry.block;
    return nullptr;
}

std::size_t BlockList::indexOf(BlockId id) const {
    std::size_t index = 0;
    for (const Ref<Chunk>& chunk : chunks_) {
        for (const Entry& entry : *chunk) {
            if (entry.id == id)
                return index;
            ++index;
        }
    }
    return index;
}

BlockList BlockList::replace(std::size_t index, const Block& block) const {
    return splice(index, 1, std::span(&block, 1));
}

BlockList BlockList::insert(std::size_t index, std::span<const Block> blocks) const {
    return splice(index, 0, blocks);
}

BlockList BlockList::erase(std::size_t index, std::size_t count) const { return splice(index, count, {}); }

BlockList BlockList::splice(std::size_t index, std::size_t count, std::span<const Block> blocks) const {
    assert(index <= size() && count <= size() - index);
    const Spot from = locate(index);
    const Spot to = locate(index + count);

    // The chunks [first, last) are replaced by pieces of `entries`.
    std::size_t first = from.chunk;
    std::size_t last = to.chunk;
    Chunk entries;
    if (from.offset > 0)
        entries.assign(chunks_[first]->begin(),
                       chunks_[first]->begin() + static_cast<std::ptrdiff_t>(from.offset));
    std::ranges::transform(blocks, std::back_inserter(entries), entryOf);
    if (to.offset > 0) {
        entries.insert(entries.end(), chunks_[last]->begin() + static_cast<std::ptrdiff_t>(to.offset),
                       chunks_[last]->end());
        ++last;
    }

    // Join with a neighbour whenever both fit into one chunk. This keeps the rule stated at chunks().
    std::vector<Chunk> pieces = cut(entries);
    if (pieces.empty() && first > 0 && last < chunks_.size() &&
        fitTogether(*chunks_[first - 1], *chunks_[last]))
        pieces.push_back(*chunks_[last++]);
    if (!pieces.empty() && first > 0 && fitTogether(*chunks_[first - 1], pieces.front())) {
        const Chunk& before = *chunks_[--first];
        pieces.front().insert(pieces.front().begin(), before.begin(), before.end());
    }
    if (!pieces.empty() && last < chunks_.size() && fitTogether(pieces.back(), *chunks_[last])) {
        const Chunk& after = *chunks_[last++];
        pieces.back().insert(pieces.back().end(), after.begin(), after.end());
    }

    BlockList result;
    result.chunks_.reserve(chunks_.size() - (last - first) + pieces.size());
    const auto old = chunks_.begin();
    result.chunks_.assign(old, old + static_cast<std::ptrdiff_t>(first));
    for (Chunk& piece : pieces)
        result.chunks_.push_back(std::make_shared<const Chunk>(std::move(piece)));
    result.chunks_.insert(result.chunks_.end(), old + static_cast<std::ptrdiff_t>(last), chunks_.end());
    return result;
}

} // namespace de
