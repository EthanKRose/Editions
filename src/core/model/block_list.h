#pragma once

#include "core/model/ids.h"

#include <cstddef>
#include <iterator>
#include <span>
#include <variant>
#include <vector>

namespace de {

struct Paragraph;
struct Table;
struct FieldBlock;
struct Wrapper;
struct OpaqueBlock;

// One block of a story, cell or container. The pointer is never null in a valid document.
using Block = std::variant<Ref<Paragraph>, Ref<Table>, Ref<FieldBlock>, Ref<Wrapper>, Ref<OpaqueBlock>>;
bool operator==(const Block&, const Block&); // deep, unlike == on the pointers inside; use sameNode for those

// The block's ID; none for a null pointer.
BlockId blockId(const Block& block);

// Whether both are the very same node, which implies equal content.
bool sameNode(const Block& a, const Block& b);

// An immutable sequence of blocks. Every change returns a new list that shares all chunks it did not touch,
// so it costs one or two chunks and the spine, whatever the length.
class BlockList {
public:
    // The ID stands beside the pointer, so a search by ID reads contiguous memory.
    struct Entry {
        BlockId id;
        Block block;
    };
    using Chunk = std::vector<Entry>;
    static constexpr std::size_t maxChunk = 128;

    // Forward iteration over the blocks. Valid as long as the list it came from.
    class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = Block;
        using difference_type = std::ptrdiff_t;
        using pointer = const Block*;
        using reference = const Block&;

        Iterator() = default;
        reference operator*() const { return (**chunk_)[index_].block; }
        pointer operator->() const { return &**this; }
        Iterator& operator++() {
            if (++index_ == (*chunk_)->size()) {
                ++chunk_;
                index_ = 0;
            }
            return *this;
        }
        Iterator operator++(int) {
            Iterator old = *this;
            ++*this;
            return old;
        }
        friend bool operator==(const Iterator&, const Iterator&) = default;

    private:
        friend class BlockList;
        explicit Iterator(const Ref<Chunk>* chunk) : chunk_(chunk) {}

        const Ref<Chunk>* chunk_ = nullptr;
        std::size_t index_ = 0;
    };

    BlockList() = default;
    explicit BlockList(std::span<const Block> blocks);

    bool empty() const { return chunks_.empty(); }
    std::size_t size() const; // walks the spine
    Iterator begin() const { return Iterator(chunks_.data()); }
    Iterator end() const { return Iterator(chunks_.data() + chunks_.size()); }

    // The caller ensures index < size(), and for front and back that the list is not empty.
    const Block& at(std::size_t index) const; // walks the spine; to visit all blocks, iterate
    const Block& front() const;
    const Block& back() const;

    // The child with this ID, or nullptr, and its index, or size(). A linear scan of the IDs.
    const Block* find(BlockId id) const;
    std::size_t indexOf(BlockId id) const;

    // The caller ensures the index or range lies in the list; insert also takes index == size().
    [[nodiscard]] BlockList replace(std::size_t index, const Block& block) const;
    [[nodiscard]] BlockList insert(std::size_t index, std::span<const Block> blocks) const;
    [[nodiscard]] BlockList erase(std::size_t index, std::size_t count = 1) const;
    // All of the above at once: `blocks` take the place of `count` blocks from index on.
    [[nodiscard]] BlockList splice(std::size_t index, std::size_t count, std::span<const Block> blocks) const;

    // For comparing two versions of a list by what they share. None is empty or longer than maxChunk, and two
    // neighbours together always hold more than maxChunk, so repeated erasing leaves no trail of tiny chunks.
    std::span<const Ref<Chunk>> chunks() const { return chunks_; }

private:
    struct Spot {
        std::size_t chunk, offset;
    };
    Spot locate(std::size_t index) const;

    std::vector<Ref<Chunk>> chunks_;
};
bool operator==(const BlockList&, const BlockList&); // deep, whatever the chunks

} // namespace de
