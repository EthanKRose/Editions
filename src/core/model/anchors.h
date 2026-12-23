#pragma once

#include "core/model/ids.h"
#include "core/model/opaque.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace de {

// A place in a paragraph: a UTF-16 offset from 0 to the length of its text.
struct Position {
    BlockId block;
    std::uint32_t offset = 0;

    friend bool operator==(const Position&, const Position&) = default;
};

enum class AnchorKind : std::uint8_t { Bookmark, CommentRange, InlineWrapper, OpaqueRange };

// A range that survives edits (SPEC 6.1).
struct Anchor {
    AnchorId id;
    AnchorKind kind = AnchorKind::Bookmark;
    Position start, end;

    friend bool operator==(const Anchor&, const Anchor&) = default;
};
static_assert(std::is_trivially_copyable_v<Anchor>);

// What the kind needs; the rest stays empty.
struct AnchorPayload {
    std::u16string name;       // Bookmark
    Ref<OpaqueXml> xml;        // InlineWrapper, OpaqueRange: not null
    CommentId comment;         // CommentRange: the thread's root
    UnknownProps unknown = {}; // of the range's markers, such as w:colFirst
};
bool operator==(const AnchorPayload&, const AnchorPayload&);

struct AnchorRecord {
    Anchor anchor;
    Ref<AnchorPayload> payload = emptyOf<AnchorPayload>(); // never null
};
bool operator==(const AnchorRecord&, const AnchorRecord&);

// All anchors of a document, sorted by ID. Immutable. Copying it copies the anchors and shares the
// payloads.
class AnchorTable {
public:
    AnchorTable() = default;
    explicit AnchorTable(std::vector<AnchorRecord> records);
    // Other positions for the same anchors, given in the same order. Shares all payloads with `old`.
    AnchorTable(const AnchorTable& old, std::vector<Anchor> moved);

    std::span<const Anchor> anchors() const { return anchors_; }
    std::size_t size() const { return anchors_.size(); }
    AnchorRecord at(std::size_t index) const; // the caller ensures index < size()
    // The payload alone, without a copy. The same condition; valid while this table lives.
    const Ref<AnchorPayload>& payload(std::size_t index) const { return (*payloads_)[index]; }
    std::optional<AnchorRecord> find(AnchorId id) const;

private:
    using Payloads = std::vector<Ref<AnchorPayload>>;

    std::vector<Anchor> anchors_;
    Ref<Payloads> payloads_ = emptyOf<Payloads>(); // one per anchor, in the same order
};
bool operator==(const AnchorTable&, const AnchorTable&);

} // namespace de
