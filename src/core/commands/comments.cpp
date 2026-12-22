#include "core/commands/comments.h"

#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/edit/block_path.h"
#include "core/model/comments.h"
#include "core/text/graphemes.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace de {

namespace {

// The threads of a document. Refers to it.
class Threads {
public:
    // Finds the root of each comment in one pass. A damaged file can have replies to replies, and circles: of
    // such a circle the lowest ID is the root.
    explicit Threads(const Document& document) : document_(document) {
        const auto all = document.comments->all();
        roots_.resize(all.size());
        std::vector<bool> isOnPath(all.size());
        std::vector<std::size_t> path;
        for (std::size_t start = 0; start < all.size(); ++start) {
            path.clear();
            std::size_t at = start;
            while (roots_[at] == CommentId{} && !isOnPath[at]) {
                isOnPath[at] = true;
                path.push_back(at);
                if (const std::optional<CommentId>& parent = all[at].parent)
                    at = indexOf(*parent);
            }
            CommentId root = roots_[at];
            if (root == CommentId{}) { // where the path closes: alone, or in a circle
                root = all[at].id;
                for (auto each = path.rbegin(); *each != at; ++each)
                    root = std::min(root, all[*each].id);
            }
            for (const std::size_t each : path)
                roots_[each] = root;
        }
    }

    // The root of the thread with this comment, if that is shown: it has an anchor.
    std::optional<CommentId> shownRoot(CommentId comment) const {
        if (!document_.comments->find(comment))
            return {};
        const CommentId root = rootOf(comment);
        return anchorsOf(root).empty() ? std::nullopt : std::optional(root);
    }
    // The comment must exist.
    CommentId rootOf(CommentId comment) const { return roots_[indexOf(comment)]; }

    std::vector<AnchorRecord> anchorsOf(CommentId root) const {
        std::vector<AnchorRecord> result;
        const AnchorTable& anchors = *document_.anchors;
        for (std::size_t i = 0; i < anchors.size(); ++i)
            if (anchors.anchors()[i].kind == AnchorKind::CommentRange &&
                rootOf(anchors.payload(i)->comment) == root)
                result.push_back(anchors.at(i));
        return result;
    }

private:
    std::size_t indexOf(CommentId id) const {
        return static_cast<std::size_t>(document_.comments->find(id) - document_.comments->all().data());
    }

    const Document& document_;
    std::vector<CommentId> roots_; // in the order of the table
};

Error notShown() { return {ErrorCode::InvalidArgument, "there is no such comment", {}}; }

bool isBlank(char16_t unit) {
    return unit == u' ' || unit == u'\t' || unit == u'\n' || unit == 0xA0 || unit == 0x3000 ||
           (unit >= 0x2000 && unit <= 0x200A);
}

// The word at the caret, or an empty range. The caret steps over field markers.
Range wordAtCaret(const Document& document, Position caret) {
    const Ref<Paragraph> paragraph = findParagraph(document, caret.block);
    const std::u16string& text = paragraph->text;
    const auto isMarker = [&](std::uint32_t offset) {
        return markerAt(*paragraph, offset) != MarkerRole::None;
    };
    std::uint32_t behind = caret.offset, before = caret.offset;
    while (behind < text.size() && isMarker(behind))
        ++behind;
    while (before > 0 && isMarker(before - 1))
        --before;
    if (behind == text.size() || isBlank(text[behind])) {
        if (before == 0 || isBlank(text[before - 1]))
            return {caret, caret};
        behind = before - 1;
    }
    const WordRange word = wordAt(text, behind);
    return {{caret.block, static_cast<std::uint32_t>(word.begin)},
            {caret.block, static_cast<std::uint32_t>(word.end)}};
}

std::optional<StyleId> textStyle(const StyleSheet& sheet) {
    for (const Ref<Style>& style : sheet.styles)
        if (style->kind == StyleKind::Paragraph && style->name == u"annotation text")
            return style->id;
    return {};
}

// A story with one paragraph for each line.
Ref<Story> storyOf(const Document& document, std::u16string_view text, IdSource& ids) {
    ParagraphProps props;
    props.style = textStyle(*document.styles);
    const auto look = std::make_shared<const ParagraphProps>(std::move(props));
    std::vector<Block> blocks;
    const std::u16string lines = typed(text);
    for (std::size_t begin = 0; begin <= lines.size();) {
        const std::size_t end = std::min(lines.find(u'\n', begin), lines.size());
        Paragraph line;
        line.id = ids.next<BlockId>();
        line.props = look;
        line.text = lines.substr(begin, end - begin);
        if (!line.text.empty()) {
            Run run;
            run.end = static_cast<std::uint32_t>(line.text.size());
            line.runs = {std::move(run)};
        }
        blocks.emplace_back(std::make_shared<const Paragraph>(std::move(line)));
        begin = end + 1;
    }
    Story result;
    result.id = ids.next<StoryId>();
    result.kind = StoryKind::Comment;
    result.blocks = BlockList(blocks);
    return std::make_shared<const Story>(std::move(result));
}

void setTable(Draft& draft, std::vector<Comment> comments) {
    draft.add(SetPart{std::make_shared<const CommentTable>(std::move(comments))});
}

std::vector<Comment> commentsOf(const Document& document) {
    const auto all = document.comments->all();
    return {all.begin(), all.end()};
}

// Adds a new comment with its story, and returns its ID.
CommentId addTo(Draft& draft, const EditContext& context, std::u16string_view text,
                std::u16string_view initials, std::optional<CommentId> parent) {
    const Ref<Story> story = storyOf(context.document, text, context.ids);
    draft.add(SetPart{SetStory{story}});
    Comment comment;
    comment.id = context.ids.next<CommentId>();
    comment.author = context.author;
    comment.initials = legalText(initials);
    comment.dateText = revisionDate(context.wallClock());
    comment.parent = parent;
    comment.story = story->id;
    std::vector<Comment> comments = commentsOf(context.document);
    comments.push_back(comment);
    setTable(draft, std::move(comments));
    return comment.id;
}

// The selection stays, which is not where a Draft puts its caret.
Transaction finished(const Draft& draft, UndoLabel label) {
    Transaction result = draft.finish(label);
    result.selectionAfter.reset();
    return result;
}

} // namespace

Result<Transaction> addComment(const EditContext& context, std::u16string_view text,
                               std::u16string_view initials) {
    const Document& document = context.document;
    std::optional<Range> range = rangeBetween(document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    const StoryKind kind = findNode(document, range->from.block).value_or(BlockPath()).story->kind;
    if (kind != StoryKind::Body && kind != StoryKind::Footnote)
        return Error{ErrorCode::InvalidArgument, "only the text and its notes can have comments", {}};
    if (range->isEmpty())
        range = wordAtCaret(document, range->from);
    if (range->isEmpty())
        return Error{ErrorCode::InvalidArgument, "there is nothing here to comment on", {}};

    Draft draft(document, context.selection.head);
    AnchorPayload payload;
    payload.comment = addTo(draft, context, text, initials, {});
    const AnchorId id = context.ids.next<AnchorId>();
    draft.add(SetAnchor{id, AnchorRecord{{id, AnchorKind::CommentRange, range->from, range->to},
                                         std::make_shared<const AnchorPayload>(std::move(payload))}});
    return finished(draft, UndoLabel::AddComment);
}

Result<Transaction> replyToComment(const EditContext& context, CommentId comment, std::u16string_view text,
                                   std::u16string_view initials) {
    const std::optional<CommentId> root = Threads(context.document).shownRoot(comment);
    if (!root)
        return notShown();
    Draft draft(context.document, context.selection.head);
    addTo(draft, context, text, initials, root);
    return finished(draft, UndoLabel::ReplyToComment);
}

Result<Transaction> resolveComment(const EditContext& context, CommentId comment, bool isResolved) {
    const std::optional<CommentId> root = Threads(context.document).shownRoot(comment);
    if (!root)
        return notShown();
    std::vector<Comment> comments = commentsOf(context.document);
    const auto found = std::ranges::find(comments, *root, &Comment::id);
    if (found->resolved == isResolved)
        return Transaction{};
    found->resolved = isResolved;
    Draft draft(context.document, context.selection.head);
    setTable(draft, std::move(comments));
    return finished(draft, isResolved ? UndoLabel::ResolveComment : UndoLabel::ReopenComment);
}

Result<Transaction> deleteComment(const EditContext& context, CommentId comment) {
    const Document& document = context.document;
    const Threads threads(document);
    const std::optional<CommentId> root = threads.shownRoot(comment);
    if (!root)
        return notShown();
    const bool isThread = *root == comment;
    std::vector<Comment> kept;
    std::set<StoryId> gone;
    for (const Comment& each : document.comments->all()) {
        if (each.id == comment || (isThread && threads.rootOf(each.id) == *root)) {
            gone.insert(each.story);
            continue;
        }
        kept.push_back(each);
        if (each.parent == comment) // only in a damaged file
            kept.back().parent = each.id == *root ? std::nullopt : root;
    }
    for (const Comment& each : kept) // in a damaged file, comments may share a story
        gone.erase(each.story);

    Draft draft(document, context.selection.head);
    const std::vector<AnchorRecord> anchors = threads.anchorsOf(*root);
    for (const AnchorRecord& record : anchors) {
        const AnchorId id = record.anchor.id;
        if (isThread) {
            draft.add(SetAnchor{id, {}});
        } else if (record.payload->comment == comment) { // only in a damaged file
            AnchorPayload payload = *record.payload;
            payload.comment = *root;
            draft.add(SetAnchor{
                id, AnchorRecord{record.anchor, std::make_shared<const AnchorPayload>(std::move(payload))}});
        }
    }
    setTable(draft, std::move(kept));
    for (const StoryId story : gone)
        draft.add(SetPart{RemoveStory{story}});

    Transaction result = finished(draft, UndoLabel::DeleteComment);
    const auto isGone = [&](Position place) {
        const std::optional<BlockPath> path = findNode(document, place.block);
        return path && gone.contains(path->story->id);
    };
    const Position start = anchors.front().anchor.start;
    if (isGone(context.selection.head) && !isGone(start))
        result.selectionAfter = Selection{start, start};
    return result;
}

} // namespace de
