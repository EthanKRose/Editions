#pragma once

#include "core/edit/editor.h"
#include "core/model/document.h"

#include <cstdint>
#include <string>
#include <string_view>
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

    // Another name each time.
    std::u16string next(std::u16string_view prefix);

private:
    const WallClock& clock_;
    std::vector<const Document*> unread_;
    std::unordered_set<std::u16string> used_; // as of foldedName()
    std::uint32_t last_ = 0;                  // 0 before the first name
};

} // namespace de
