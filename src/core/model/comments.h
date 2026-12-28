#pragma once

#include "core/model/ids.h"
#include "core/model/opaque.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace de {

// A comment or a reply (SPEC 6.2). Its text is a story. The root of a thread owns the CommentRange anchor.
struct Comment {
    CommentId id;
    std::u16string author, initials;
    std::string dateText; // as in the file
    std::optional<CommentId> parent;
    bool resolved = false;
    StoryId story;
    std::string docxId, docxParagraphId, docxDurableId; // kept from the file, empty for new comments
    // The file has a comment that no text refers to. Others without an anchor were deleted.
    bool hadNoPlace = false;
    UnknownProps unknown;

    friend bool operator==(const Comment&, const Comment&) = default;
};

// All comments of a document, sorted by ID. Immutable. Threads without an anchor stay in it.
class CommentTable {
public:
    CommentTable() = default;
    explicit CommentTable(std::vector<Comment> comments);

    std::span<const Comment> all() const { return comments_; }
    const Comment* find(CommentId id) const; // nullptr if there is none

    friend bool operator==(const CommentTable&, const CommentTable&) = default;

private:
    std::vector<Comment> comments_;
};

} // namespace de
