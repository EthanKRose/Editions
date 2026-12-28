#pragma once

#include "core/model/document.h"
#include "io/base/cancel_token.h"

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Internal to the .docx exporter and its check: which stories and comments go into the file. What the user
// has deleted stays in the document, for undo, and must not get into the file (SPEC 6.1). Valid as long as
// the document.
struct WrittenContent {
    std::set<StoryId> stories; // the body, and the headers, footers and notes that it refers to
    // Those with a place in these stories, with their replies, and those that something kept mentions or that
    // had no place in the file either.
    std::vector<const Comment*> comments;
    std::set<std::string> mentions; // in kept content, such as "commentReference 3"

    bool isMentioned(std::string_view element, std::string_view id) const {
        return mentions.contains(std::string(element) + " " + std::string(id));
    }
};
WrittenContent writtenContentOf(const Document& document, const CancelToken& cancel);

} // namespace de
