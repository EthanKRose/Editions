#include "core/commands/draft.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace de {

namespace {

PairCounts pairsIn(const Story& story) {
    PairCounts result;
    walk(story.blocks, [&result](BlockId /*id*/, const Paragraph* paragraph) {
        if (paragraph)
            countPairs(paragraph->objects, result);
    });
    return result;
}

Ref<Paragraph> withoutText(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to) {
    InlineSlice left = sliceOf(paragraph, 0, from);
    const InlineSlice rest = sliceOf(paragraph, to, static_cast<std::uint32_t>(paragraph.text.size()));
    appendRuns(left.runs, rest.runs);
    left.objects.insert(left.objects.end(), rest.objects.begin(), rest.objects.end());
    Paragraph result = paragraph;
    result.text = left.text + rest.text;
    result.runs = std::move(left.runs);
    result.objects = std::move(left.objects);
    return std::make_shared<const Paragraph>(std::move(result));
}

} // namespace

void deleteLoneMarkers(Draft& draft, const Document& before) {
    const std::optional<BlockPath> path =
        draft.touchesMarkers() ? findNode(draft.document(), draft.caret().block) : std::nullopt;
    if (!path)
        return;
    const PairCounts complete = pairsIn(*before.stories->find(path->story->id));
    for (bool isDone = false; !isDone;) {
        const Ref<Story> story = draft.document().stories->find(path->story->id);
        const PairCounts left = pairsIn(*story);
        const auto isBroken = [&](const InlineObject& object) {
            PairCounts own;
            countPairs({object}, own);
            return std::ranges::any_of(own, [&](const auto& pair) {
                const auto all = complete.find(pair.first);
                return all != complete.end() && left.at(pair.first) != all->second; // else it is a new field
            });
        };
        std::map<BlockId, std::vector<std::uint32_t>> found; // the last ones first
        std::map<BlockId, Ref<Paragraph>> changed;
        walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
            if (!paragraph)
                return;
            std::size_t object = paragraph->objects.size();
            for (std::size_t i = paragraph->text.size(); object > 0 && i-- > 0;) {
                if (paragraph->text[i] != objectCharacter || !isBroken(paragraph->objects[--object]))
                    continue;
                const auto offset = static_cast<std::uint32_t>(i);
                found[id].push_back(offset);
                Ref<Paragraph>& now = changed[id];
                now = withoutText(now ? *now : *paragraph, offset, offset + 1);
            }
        });
        isDone = found.empty();
        replaceInTables(draft, *story, changed);
        for (const auto& [id, paragraph] : changed)
            for (const std::uint32_t offset : found[id])
                draft.add(ReplaceText{id, offset, offset + 1});
    }
}

} // namespace de
