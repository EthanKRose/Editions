#include "core/commands/accept_changes.h"
#include "core/commands/draft.h"
#include "core/commands/slice.h"
#include "core/commands/slice_check.h"
#include "core/commands/slice_line.h"
#include "core/commands/slice_prepare.h"
#include "core/commands/slice_renewal.h"
#include "core/edit/block_path.h"
#include "core/style/style_index.h"

#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// Of a block or a node in a path.
template <class Node> bool isParagraph(const Node& node) {
    return std::holds_alternative<Ref<Paragraph>>(node);
}

// Whether nobody has given this paragraph anything yet that a paste should keep.
bool isPlainAndEmpty(const Document& document, const Paragraph& paragraph) {
    ParagraphProps direct = *paragraph.props;
    direct.style.reset();
    if (!paragraph.text.empty() || direct != ParagraphProps{})
        return false;
    const StyleIndex styles(*document.styles);
    const std::optional<StyleId>& id = paragraph.props->style;
    const Style* style = id ? styles.find(*id, StyleKind::Paragraph) : nullptr;
    return !style || style == styles.fallback(StyleKind::Paragraph); // an unknown style is the default one
}

} // namespace

void countDropped(const AnchorRecord& anchor, DropReport& dropped) {
    switch (anchor.anchor.kind) {
    case AnchorKind::Bookmark: // Word makes the hidden ones, for links and contents lists
        if (!anchor.payload || !anchor.payload->name.starts_with(u'_'))
            ++dropped[Dropped::Bookmark];
        break;
    case AnchorKind::CommentRange:
        ++dropped[Dropped::Comment];
        break;
    case AnchorKind::InlineWrapper:
        ++dropped[Dropped::ContentControl];
        break;
    case AnchorKind::OpaqueRange:
        ++dropped[Dropped::OpaqueContent];
        break;
    }
}

Result<PreparedSlice> prepareSlice(const Slice& slice, const Document& target, Position at, IdSource& ids,
                                   const WallClock& wallClock) {
    BookmarkNames names(target, wallClock);
    return prepareSlice(slice, target, at, isInControl(target, at.block, at.offset, at.offset), ids, names);
}

Result<PreparedSlice> prepareSlice(const Slice& slice, const Document& target, Position at, bool asLine,
                                   IdSource& ids, BookmarkNames& names, const BlockPath* tracked) {
    const std::optional<BlockPath> path = findNode(target, at.block);
    if (!path || !isParagraph(path->levels.front().node))
        return Error{ErrorCode::InvalidArgument, "the place is not in a paragraph", "paste"};
    const BlockPath& around = tracked ? *tracked : *path;
    bool mayEndSection = around.story->kind == StoryKind::Body;
    for (const BlockPath::Level& level : around.levels) {
        const bool isWrapper = std::holds_alternative<Ref<Wrapper>>(level.node);
        const bool isBlock = std::holds_alternative<Ref<Table>>(level.node) || isWrapper ||
                             std::holds_alternative<Ref<FieldBlock>>(level.node);
        // In a FieldBlock only its last paragraph may, and that is never a pasted one.
        mayEndSection = mayEndSection && (!isBlock || isWrapper);
    }
    if (const auto checked = checkSlice(slice, asLine ? 0 : nestingOf(around)); !checked)
        return checked.error();
    if (slice.isEmpty())
        return PreparedSlice{};

    Document content = slice.content;
    acceptChanges(content);
    Ref<Story> body = content.stories->body();
    DropReport dropped;
    if (tracked && !asLine) {
        Story plain = *body;
        plain.blocks = withoutUnpasteable(body->blocks, true, dropped);
        if (plain.blocks.empty()) {
            PreparedSlice nothing;
            nothing.dropped = std::move(dropped);
            return nothing;
        }
        body = std::make_shared<const Story>(std::move(plain));
    }
    bool openEnd = slice.openEnd && isParagraph(body->blocks.back());
    if (asLine) {
        std::optional<Document> result = asOneLine(content, !openEnd, dropped);
        if (!result)
            return Error{ErrorCode::LimitExceeded, "the text is too long for one paragraph", "paste"};
        content = *std::move(result);
        body = content.stories->body();
        openEnd = true;
    }
    const bool isInline = openEnd && body->blocks.size() == 1;
    const bool bringsProps = isInline && !asLine && slice.isAllText &&
                             isPlainAndEmpty(target, *std::get<Ref<Paragraph>>(path->levels.front().node));
    if (isInline) {
        // Nothing else is pasted, so nothing else needs a definition in the target.
        Paragraph plain = *std::get<Ref<Paragraph>>(body->blocks.front());
        if (!bringsProps)
            plain.props = emptyOf<ParagraphProps>();
        plain.mark = {};
        Story line = *body;
        line.blocks = BlockList(std::vector<Block>{std::make_shared<const Paragraph>(std::move(plain))});
        body = std::make_shared<const Story>(std::move(line));
    }

    PreparedSlice result =
        renewSlice(content, *body, target, mayEndSection ? Sections::Anywhere : Sections::Nowhere,
                   path->story->kind, ids, names);
    result.openEnd = openEnd;
    result.isInline = isInline;
    result.bringsProps = bringsProps;
    for (const auto& [kind, count] : dropped)
        result.dropped[kind] += count;
    return result;
}

} // namespace de
