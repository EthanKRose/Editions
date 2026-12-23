#pragma once

#include "core/model/anchors.h"

#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

namespace de {

// Which side a position stays on when text is inserted at it.
enum class Gravity : std::uint8_t { Before, After };

struct Mapped {
    Position pos;
    // The position was strictly inside a range that one step replaced, or anywhere in a block that one step
    // removed, also at its start or end. A range that several steps remove piece by piece leaves its
    // positions unmarked where the pieces met, so a caller that holds a range must also check whether it
    // collapsed.
    bool deleted = false;

    friend bool operator==(const Mapped&, const Mapped&) = default;
};

// Where the positions of one document version are in a later one (SPEC 5.2). Owns its data and refers to no
// document. Default-constructed it changes nothing. It does not check that a position exists.
class Mapping {
public:
    Mapping() = default;

    // `oldLength` units from `from` on became `newLength` units. The edges of a replaced range stay edges;
    // gravity decides for a pure insertion and for positions strictly inside, which are deleted.
    static Mapping replaced(BlockId block, std::uint32_t from, std::uint32_t oldLength,
                            std::uint32_t newLength);
    // Everything from `offset` on moved to the start of `newId`. At the offset gravity decides.
    static Mapping split(BlockId block, std::uint32_t offset, BlockId newId);
    // All of `second` moved to the end of `first`, which had `length` units.
    static Mapping joined(BlockId first, std::uint32_t length, BlockId second);

    // Blocks that exist only before or only after a change, and where positions in them are on the other
    // side. Neighbours share one fallback, so there are few. Position{} means that there is no such place.
    struct OneSided {
        struct Entry {
            BlockId block;
            std::uint32_t group = 0; // index into fallbacks
        };
        std::vector<Entry> blocks; // sorted by block
        std::vector<Position> fallbacks;
    };
    // A paragraph that exists on both sides with another length. Offsets stay, up to the new length. The
    // mapping does not know the text, so a kept offset may lie inside a surrogate pair of the new one.
    struct Resized {
        BlockId block;
        std::uint32_t oldLength, newLength;
    };
    // Blocks were removed, added or built anew. Positions in removed ones are deleted.
    static Mapping rebuilt(OneSided removed, OneSided added, std::vector<Resized> resized);

    Mapped map(Position position, Gravity gravity) const;
    // From the later version back to the earlier one.
    Mapping inverted() const;
    // Continues with a mapping that starts where this one ends.
    void append(const Mapping& next);

private:
    struct Joined;
    struct Replaced {
        BlockId block;
        std::uint32_t from, oldLength, newLength;
        void apply(Mapped& mapped, Gravity gravity) const;
        Replaced inverted() const;
    };
    struct Split {
        BlockId block;
        std::uint32_t offset;
        BlockId newId;
        void apply(Mapped& mapped, Gravity gravity) const;
        Joined inverted() const;
    };
    struct Joined {
        BlockId first;
        std::uint32_t length;
        BlockId second;
        void apply(Mapped& mapped, Gravity gravity) const;
        Split inverted() const;
    };
    // One entry however many blocks it covers, found by binary search. The lists are shared.
    struct Rebuilt {
        Ref<OneSided> removed, added;
        std::vector<Resized> resized; // sorted by block
        void apply(Mapped& mapped, Gravity gravity) const;
        Rebuilt inverted() const;
    };
    // A further kind of change needs only a further alternative with these two functions.
    using Change = std::variant<Replaced, Split, Joined, Rebuilt>;

    explicit Mapping(Change change) : changes_{std::move(change)} {}

    std::vector<Change> changes_; // in the order they happened
};

} // namespace de
