#pragma once

#include "core/commands/draft.h"
#include "core/edit/block_path.h"
#include "property/generator.h"
#include "support/notation.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <variant>
#include <vector>

namespace de::test::property {

// Puts blocks with tracked changes in front of the paragraph with the caret, as a file or many edits of two
// authors would have them: short paragraphs, mostly empty, between tables with inserted and deleted rows.
// Then it puts anchors of all kinds between any two places in and around them. Ordinary edits hardly ever
// give an anchor from an empty paragraph that goes into a table that stays marked.
class MarkedBlocks {
public:
    MarkedBlocks(Session& session, const Choices& choices)
        : session_(session), random_(static_cast<std::uint32_t>(choices.pick(0, std::size_t{1} << 31U))) {}

    void insert() {
        const Document& document = session_.editor.document();
        const Position caret = session_.editor.selection().head;
        const std::optional<BlockPath> path = findNode(document, caret.block);
        if (!path)
            return session_.fail("the caret is nowhere");
        const ParentId parent =
            path->levels.size() == 1
                ? ParentId(path->story->id)
                : ParentId(std::visit([](const auto& node) { return node->id; }, path->levels[1].node));
        Draft draft(document, caret);
        const std::vector<Block> added = blocks(2);
        draft.add(ReplaceChildren{parent, path->levels.front().index, 0, added});

        std::vector<Ref<Paragraph>> near;
        eachNode(BlockList(added), [&near]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                near.push_back(node);
        });
        near.push_back(findParagraph(document, caret.block));
        for (std::size_t count = 1 + pick(3); count > 0; --count)
            addAnchor(draft, near);
        session_.run(draft.finish(UndoLabel::Paste));
    }

private:
    std::size_t pick(std::size_t count) { return random_() % count; }
    template <class NewId> NewId id() { return session_.editor.context().ids.template next<NewId>(); }

    // Inserted, deleted, both or neither, each by Ann or Bo.
    Ref<RevisionMarks> marks() {
        notation::RevisionFlags flags{};
        if (pick(2) == 0)
            flags.at(pick(2)) = true;
        if (pick(2) == 0)
            flags.at(2 + pick(2)) = true;
        return notation::marksOf(flags);
    }
    Ref<Paragraph> paragraph() {
        std::vector<Piece> pieces;
        for (std::size_t count = pick(5) < 3 ? 0 : 1 + pick(2); count > 0; --count) {
            pieces.push_back(r(u"abc"));
            pieces.back().run.marks = marks();
        }
        Paragraph result = p(pieces);
        result.id = id<BlockId>();
        result.mark.marks = marks();
        return ref(std::move(result));
    }
    // A few blocks, the last one a paragraph.
    std::vector<Block> blocks(std::size_t depth) {
        std::vector<Block> result;
        if (depth == 2)
            result.emplace_back(paragraph()); // a field block has to start with one
        for (std::size_t count = pick(3); count > 0; --count) {
            if (depth > 0 && pick(2) == 0)
                result.emplace_back(table(depth - 1));
            else
                result.emplace_back(paragraph());
        }
        // In front of the paragraph with the caret there may be a table too.
        if (depth == 2 && pick(3) > 0) {
            result.emplace_back(paragraph());
            result.emplace_back(table(1));
        } else {
            result.emplace_back(paragraph());
        }
        return result;
    }
    Ref<Table> table(std::size_t depth) {
        std::vector<Ref<Row>> rows;
        for (std::size_t count = 1 + pick(2); count > 0; --count) {
            Cell only = cell();
            only.id = id<BlockId>();
            only.children = BlockList(blocks(depth));
            Row next = row(std::move(only));
            next.id = id<BlockId>();
            next.marks = marks();
            rows.push_back(ref(std::move(next)));
        }
        Table result = de::test::table(row(cell(p())));
        result.id = id<BlockId>();
        result.rows = std::move(rows);
        return ref(std::move(result));
    }

    void addAnchor(Draft& draft, const std::vector<Ref<Paragraph>>& near) {
        auto kind = static_cast<AnchorKind>(pick(4));
        const auto comments = draft.document().comments->all();
        if (kind == AnchorKind::CommentRange && comments.empty())
            kind = AnchorKind::OpaqueRange;
        const std::size_t first = pick(near.size());
        const std::size_t last =
            kind == AnchorKind::InlineWrapper ? first : first + pick(near.size() - first);
        AnchorPayload payload;
        if (kind == AnchorKind::Bookmark)
            payload.name = u"x";
        else if (kind == AnchorKind::CommentRange)
            payload.comment = comments.front().id;
        else
            payload.xml = emptyOf<OpaqueXml>();
        const auto length = static_cast<std::uint32_t>(near[first]->text.size());
        // The paragraph with the caret has controls and characters of its own.
        if (kind == AnchorKind::InlineWrapper && first + 1 < near.size() && length > 1) {
            const std::uint32_t middle = 1 + static_cast<std::uint32_t>(pick(length - 1));
            const BlockId block = near[first]->id;
            const bool hasOne =
                std::ranges::any_of(draft.document().anchors->anchors(), [&](const Anchor& each) {
                    return each.kind == AnchorKind::InlineWrapper && each.start.block == block;
                });
            if (!hasOne) // two that touch
                for (const auto& [from, to] : {std::pair(0U, middle), std::pair(middle, length)})
                    add(draft, {{}, kind, {block, from}, {block, to}}, payload);
            return;
        }
        const std::uint32_t end = first == last || last + 1 == near.size()
                                      ? 0
                                      : static_cast<std::uint32_t>(near[last]->text.size());
        add(draft, {{}, kind, {near[first]->id, 0}, {near[last]->id, end}}, payload);
    }
    void add(Draft& draft, Anchor anchor, const AnchorPayload& payload) {
        anchor.id = id<AnchorId>();
        draft.add(SetAnchor{anchor.id, AnchorRecord{anchor, ref(payload)}});
    }

    Session& session_;
    std::mt19937 random_;
};

} // namespace de::test::property
