#pragma once

#include "core/edit/editor.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/inline.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace de {

// Internal to src/core/commands: names for new hidden bookmarks (SPEC 4.6, 5.5), such as `_Toc123456789`. No
// bookmark, field or link uses them, and their numbers start from the time, so that two documents rarely
// share one.
class BookmarkNames {
public:
    // Refers to both. It reads them only when a name is needed.
    BookmarkNames(const Document& document, const WallClock& clock) : clock_(clock), unread_{&document} {}

    // The names in this document are not free either. It must live until the next name.
    void avoid(const Document& document) { unread_.push_back(&document); }

    // Whether a bookmark, field or link uses this name, or an earlier next() gave it.
    bool isUsed(std::u16string_view name);

    // Another name each time.
    std::u16string next(std::u16string_view prefix);

private:
    void read();

    const WallClock& clock_;
    std::vector<const Document*> unread_;
    std::unordered_set<std::u16string> used_; // as of foldedName()
    std::uint32_t last_ = 0;                  // 0 before the first name
};

// What becomes of the bookmarks of a slice, and of the names in what refers to them (SPEC 5.5). Names that
// differ only in the case of A to Z are one, as in fields.
class PastedBookmarks {
public:
    // `names` avoids those of the target. It must live as long as this, and the slice as long as both.
    PastedBookmarks(const Document& slice, const Document& target, BookmarkNames& names);

    // The name that this one of the slice gets, once for each. Nothing if it is left out, because its name is
    // taken; a hidden one, whose name starts with `_`, has got a new name instead.
    std::optional<std::u16string> nameOf(const AnchorRecord& bookmark);

    // The new name of the bookmark that this link or field target means, or nothing if it stays. From another
    // document, a hidden one that is not in the slice gets a name that nothing has, always the same.
    std::optional<std::u16string> renamed(std::u16string_view name);
    // The same in the target and the instruction of a field.
    void renameIn(FieldSpec& spec);

private:
    BookmarkNames& names_;
    bool isSame_;                                         // both are versions of one document
    std::unordered_set<std::u16string> taken_;            // folded: in the target, and new ones
    std::unordered_set<std::u16string> brought_;          // folded: the hidden ones of the slice
    std::unordered_map<AnchorId, std::u16string> hidden_; // all hidden ones of the slice, as they are now
    std::unordered_map<std::u16string, std::optional<std::u16string>> referred_; // new names by folded old
};

} // namespace de
