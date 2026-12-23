#include "core/commands/draft.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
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

bool isInCounts(const PairCounts& counts, const InlineObject& object) {
    PairCounts own;
    countPairs({object}, own);
    return std::ranges::any_of(own, [&counts](const auto& pair) { return counts.contains(pair.first); });
}

} // namespace

Ref<Field> withMarkers(const Ref<Field>& field, const ChangeMarker& change) {
    const InlineSlice& old = field->cached;
    InlineSlice now;
    bool isChanged = false;
    std::uint32_t begin = 0;
    std::size_t index = 0;
    for (const Run& run : old.runs) {
        for (; begin < run.end; ++begin) {
            Run own = run;
            own.end = 1;
            if (old.text[begin] == objectCharacter) {
                InlineObject object = old.objects[index++];
                if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object);
                    opaque && (*opaque)->role != MarkerRole::None) {
                    std::optional<Run> changed = change((*opaque)->pair, own);
                    isChanged = isChanged || !changed || !sameAttributes(*changed, own);
                    if (!changed)
                        continue;
                    own = *std::move(changed);
                    own.end = 1;
                } else if (const auto* held = std::get_if<Ref<Field>>(&object)) {
                    Ref<Field> inner = withMarkers(*held, change);
                    isChanged = isChanged || inner != *held;
                    object = std::move(inner);
                }
                now.objects.push_back(std::move(object));
            }
            now.text += old.text[begin];
            appendRuns(now.runs, {std::move(own)});
        }
    }
    if (!isChanged)
        return field;
    Field result = *field;
    result.cached = std::move(now);
    return std::make_shared<const Field>(std::move(result));
}

Ref<Paragraph> withObject(const Paragraph& paragraph, std::uint32_t offset, InlineObject object) {
    const auto before =
        std::ranges::count(std::u16string_view(paragraph.text).substr(0, offset), objectCharacter);
    Paragraph result = paragraph;
    result.objects[static_cast<std::size_t>(before)] = std::move(object);
    return std::make_shared<const Paragraph>(std::move(result));
}

void deleteLoneMarkers(Draft& draft, const Document& before, bool isPart) {
    const std::optional<BlockPath> path =
        isPart || draft.touchesMarkers() ? findNode(draft.document(), draft.caret().block) : std::nullopt;
    if (!path)
        return;
    const PairCounts complete = pairsIn(*before.stories->find(path->story->id));
    const Ref<Story> story = draft.document().stories->find(path->story->id);
    PairCounts broken = pairsIn(*story);
    std::erase_if(broken, [&complete](const auto& pair) {
        const auto all = complete.find(pair.first);
        return all == complete.end() || pair.second == all->second; // the first: it is a new field
    });
    if (broken.empty())
        return;
    const ChangeMarker change = [&broken](PairId pair, const Run& run) {
        return broken.contains(pair) ? std::nullopt : std::optional(run);
    };
    struct Lone {
        std::uint32_t offset;
        Ref<Field> left; // the field that holds it, without it; null for a marker in the text
    };
    std::map<BlockId, std::vector<Lone>> found; // the last ones first
    std::map<BlockId, Ref<Paragraph>> changed;
    walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
        if (!paragraph)
            return;
        std::size_t object = paragraph->objects.size();
        for (std::size_t i = paragraph->text.size(); object > 0 && i-- > 0;) {
            if (paragraph->text[i] != objectCharacter || !isInCounts(broken, paragraph->objects[--object]))
                continue;
            const auto offset = static_cast<std::uint32_t>(i);
            const auto* field = std::get_if<Ref<Field>>(&paragraph->objects[object]);
            const Ref<Field> left = field ? withMarkers(*field, change) : nullptr;
            found[id].push_back({offset, left});
            Ref<Paragraph>& now = changed[id];
            const Paragraph& last = now ? *now : *paragraph;
            now = left ? withObject(last, offset, left) : withoutText(last, offset, offset + 1);
        }
    });
    replaceInTables(draft, *story, changed);
    for (const auto& [id, paragraph] : changed)
        for (const auto& [offset, left] : found[id]) {
            if (left)
                draft.add(ReplaceObject{id, offset, left});
            else
                draft.add(ReplaceText{id, offset, offset + 1});
        }
}

} // namespace de
