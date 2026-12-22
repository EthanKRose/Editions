#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace de {

// Shared, read-only ownership: how the document holds every node and part. == compares pointers.
template <class T> using Ref = std::shared_ptr<const T>;

// One shared default-constructed T. The default for pointers that must not be null.
template <class T> const Ref<T>& emptyOf() {
    static const Ref<T> empty = std::make_shared<const T>();
    return empty;
}

// A counter value with its own type per Tag. 0 means "none", except where the type says otherwise.
template <class Tag> struct Id {
    std::uint64_t value = 0;

    friend constexpr auto operator<=>(const Id&, const Id&) = default;
};

using DocumentId = Id<struct DocumentTag>; // see Document::id
using BlockId = Id<struct BlockTag>;       // never reused, never saved to a file (SPEC 4.1)
using StoryId = Id<struct StoryTag>;
using AnchorId = Id<struct AnchorTag>;
using CommentId = Id<struct CommentTag>;
using PairId = Id<struct PairTag>; // joins the markers of one field (SPEC 4.6)
using MoveId = Id<struct MoveTag>; // joins the halves of a tracked move (SPEC 6.6)
using NumId = Id<struct NumTag>;   // w:numId; 0 is "no numbering", also over a style that has it
using AbstractNumId = Id<struct AbstractNumTag>; // w:abstractNumId; here 0 is an ordinary value

} // namespace de

template <class Tag> struct std::hash<de::Id<Tag>> {
    std::size_t operator()(de::Id<Tag> id) const noexcept { return std::hash<std::uint64_t>{}(id.value); }
};
