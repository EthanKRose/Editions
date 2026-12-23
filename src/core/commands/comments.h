#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"

#include <string_view>

namespace de {

// Commands on comments (SPEC 6.2). See text.h for what holds for all commands. The author is that of the
// context, the time that of its wall clock, in UTC. Comments are never tracked. Each line of `text` becomes
// a paragraph in the style `annotation text`, if the document has it. The commands for a comment refuse one
// that does not exist or whose thread is not shown because the text around it was deleted.

// Whether text in such a story can have comments: not in headers, footers and comments, where Word has none.
constexpr bool mayHaveComments(StoryKind kind) {
    return kind == StoryKind::Body || kind == StoryKind::Footnote;
}

// Starts a thread on the selection, or with only a caret on the word at it: the one behind it, or else the
// one that ends there. Refused if there is none, and where mayHaveComments() says no. Deleted text can have
// one too.
Result<Transaction> addComment(const EditContext& context, std::u16string_view text,
                               std::u16string_view initials);

// Adds a comment to the end of the thread that this one is in.
Result<Transaction> replyToComment(const EditContext& context, CommentId comment, std::u16string_view text,
                                   std::u16string_view initials);

// Marks the thread that this comment is in as resolved or open.
Result<Transaction> resolveComment(const EditContext& context, CommentId comment, bool isResolved = true);

// Deletes the whole thread if this comment started it, or else only the one reply. A caret in what goes moves
// to the start of the commented text.
Result<Transaction> deleteComment(const EditContext& context, CommentId comment);

} // namespace de
