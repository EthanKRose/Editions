#include "core/edit/block_path.h"
#include "core/edit/step.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace de {

namespace {

Error invalid(BlockId block, std::string message) {
    return {ErrorCode::InvalidArgument, std::move(message), "block " + std::to_string(block.value)};
}

std::uint32_t lengthOf(std::u16string_view text) { return static_cast<std::uint32_t>(text.size()); }

// --- Checks

Result<void> checkRange(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to) {
    if (from > to || to > paragraph.text.size())
        return invalid(paragraph.id, "the range is not in the paragraph");
    if (insideSurrogatePair(paragraph.text, from) || insideSurrogatePair(paragraph.text, to))
        return invalid(paragraph.id, "the range splits a surrogate pair");
    return {};
}

Result<void> checkRuns(const std::vector<Run>& runs, std::u16string_view text, BlockId block) {
    std::uint32_t end = 0;
    for (const Run& run : runs) {
        if (run.end <= end || run.end > text.size())
            return invalid(block, "a run is empty, out of order or too long");
        if (insideSurrogatePair(text, run.end))
            return invalid(block, "a run splits a surrogate pair");
        if (!run.props)
            return invalid(block, "a run has no properties");
        end = run.end;
    }
    if (end != text.size())
        return invalid(block, "the runs do not cover the text");
    return {};
}

bool isNull(const InlineObject& object) {
    return std::visit([](const auto& held) { return !held; }, object);
}

Result<void> checkSlice(const InlineSlice& slice, BlockId block) {
    if (static_cast<std::size_t>(std::ranges::count(slice.text, objectCharacter)) != slice.objects.size())
        return invalid(block, "the number of objects differs from the number of object characters");
    if (std::ranges::any_of(slice.objects, isNull))
        return invalid(block, "an object is missing");
    return checkRuns(slice.runs, slice.text, block);
}

Result<void> checkAttrs(const ParagraphAttrs& attrs, BlockId block) {
    if (!attrs.props || !attrs.mark.props)
        return invalid(block, "the paragraph's or its mark's properties are missing");
    return {};
}

struct Target {
    BlockPath path;
    Ref<Paragraph> node;
};

Result<Target> findParagraph(const Document& document, BlockId id) {
    std::optional<BlockPath> path = findNode(document, id);
    if (!path)
        return invalid(id, "there is no such block");
    const auto* node = std::get_if<Ref<Paragraph>>(&path->levels.front().node);
    if (!node)
        return invalid(id, "the block is not a paragraph");
    Ref<Paragraph> paragraph = *node;
    return Target{std::move(*path), std::move(paragraph)};
}

// --- Content

// Text that a paragraph may hold; the slice has an object for each object character.
std::u16string legalContent(std::u16string_view text) {
    std::u16string result = legalText(text);
    for (std::size_t i = 0; i < text.size(); ++i)
        if (text[i] == objectCharacter)
            result[i] = objectCharacter;
    return result;
}

// Appends runs that count from the end of `runs`, merging neighbours that are equal (SPEC 4.3, rule 2).
void appendRuns(std::vector<Run>& runs, const std::vector<Run>& added) {
    const std::uint32_t start = runs.empty() ? 0 : runs.back().end;
    for (Run run : added) {
        run.end += start;
        if (!runs.empty() && sameAttributes(runs.back(), run))
            runs.back().end = run.end;
        else
            runs.push_back(std::move(run));
    }
}

// [from, to) of a paragraph's content, with the very runs and objects it has.
InlineSlice sliceOf(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to) {
    InlineSlice result;
    result.text = paragraph.text.substr(from, to - from);
    for (const Run& run : paragraph.runs) {
        if (run.end <= from)
            continue;
        if (from == to)
            break;
        result.runs.push_back(run);
        result.runs.back().end = std::min(run.end, to) - from;
        if (run.end >= to)
            break;
    }
    const auto text = paragraph.text.begin();
    const auto before = std::count(text, text + static_cast<std::ptrdiff_t>(from), objectCharacter);
    const auto first = paragraph.objects.begin() + before;
    result.objects.assign(first, first + std::ranges::count(result.text, objectCharacter));
    return result;
}

void append(Paragraph& paragraph, const InlineSlice& slice) {
    paragraph.text += slice.text;
    appendRuns(paragraph.runs, slice.runs);
    paragraph.objects.insert(paragraph.objects.end(), slice.objects.begin(), slice.objects.end());
}

ParagraphAttrs attrsOf(const Paragraph& paragraph) {
    // Names every member, so that a new one, which steps would lose, does not compile here.
    const auto& [id, text, runs, objects, props, propsChange, mark] = paragraph;
    return {props, propsChange, mark};
}

Paragraph emptyParagraph(BlockId id, const ParagraphAttrs& attrs) {
    Paragraph result;
    result.id = id;
    result.props = attrs.props;
    result.propsChange = attrs.propsChange;
    result.mark = attrs.mark;
    return result;
}

// Whether both share with their neighbours whatever the other one does. Equality of a single paragraph does
// not see that: the action that made a mark and the next paragraph's formatting, a link that continues.
bool samePointers(const Paragraph& a, const Paragraph& b) {
    return a.props == b.props && a.propsChange == b.propsChange && a.mark.props == b.mark.props &&
           a.mark.marks == b.mark.marks && a.mark.sectionBreak == b.mark.sectionBreak &&
           std::ranges::equal(a.runs, b.runs, {}, &Run::link, &Run::link);
}

// The result as a node: the old one if nothing can tell them apart.
Ref<Paragraph> nodeFor(Paragraph result, const Ref<Paragraph>& old) {
    return old && samePointers(*old, result) && *old == result
               ? old
               : std::make_shared<const Paragraph>(std::move(result));
}

void replaceTarget(Document& working, const Target& target, Paragraph changed) {
    const Block block = std::make_shared<const Paragraph>(std::move(changed));
    replaceBlocks(working, target.path, 1, std::span(&block, 1));
}

// --- The steps. Each checks everything before it changes `working`.

Result<Applied> apply(Document& working, const ReplaceText& step) {
    const Result<Target> target = findParagraph(working, step.block);
    if (!target)
        return target.error();
    const Paragraph& old = *target.value().node;
    if (const auto checked = checkRange(old, step.from, step.to); !checked)
        return checked.error();
    if (const auto checked = checkSlice(step.slice, step.block); !checked)
        return checked.error();
    const std::uint32_t removed = step.to - step.from;
    if (!fitsParagraph(old.text.size() - removed, step.slice.text.size()))
        return invalid(step.block, "the paragraph would be too long");

    const std::uint32_t added = lengthOf(step.slice.text);
    Paragraph changed = emptyParagraph(old.id, attrsOf(old));
    changed.text.reserve(old.text.size() - removed + added);
    append(changed, sliceOf(old, 0, step.from));
    append(changed, {legalContent(step.slice.text), step.slice.runs, step.slice.objects});
    append(changed, sliceOf(old, step.to, lengthOf(old.text)));

    Applied applied{step,
                    ReplaceText{step.block, step.from, step.from + added, sliceOf(old, step.from, step.to)},
                    Mapping::replaced(step.block, step.from, removed, added)};
    replaceTarget(working, target.value(), std::move(changed));
    return applied;
}

Result<Applied> apply(Document& working, const SetRuns& step) {
    const Result<Target> target = findParagraph(working, step.block);
    if (!target)
        return target.error();
    const Paragraph& old = *target.value().node;
    if (const auto checked = checkRange(old, step.from, step.to); !checked)
        return checked.error();
    InlineSlice middle = sliceOf(old, step.from, step.to);
    if (const auto checked = checkRuns(step.runs, middle.text, step.block); !checked)
        return checked.error();

    Paragraph changed = old;
    changed.runs = sliceOf(old, 0, step.from).runs;
    appendRuns(changed.runs, step.runs);
    appendRuns(changed.runs, sliceOf(old, step.to, lengthOf(old.text)).runs);

    Applied applied{step, SetRuns{step.block, step.from, step.to, std::move(middle.runs)}, {}};
    replaceTarget(working, target.value(), std::move(changed));
    return applied;
}

Result<Applied> apply(Document& working, const ReplaceObject& step) {
    const Result<Target> target = findParagraph(working, step.block);
    if (!target)
        return target.error();
    const Paragraph& old = *target.value().node;
    if (step.offset >= old.text.size() || old.text[step.offset] != objectCharacter)
        return invalid(step.block, "there is no object at the offset");
    if (isNull(step.object))
        return invalid(step.block, "the object is missing");

    Paragraph changed = old;
    const auto text = old.text.begin();
    const auto index = std::count(text, text + static_cast<std::ptrdiff_t>(step.offset), objectCharacter);
    InlineObject& object = changed.objects[static_cast<std::size_t>(index)];

    Applied applied{step, ReplaceObject{step.block, step.offset, object}, {}};
    object = step.object;
    replaceTarget(working, target.value(), std::move(changed));
    return applied;
}

Result<Applied> apply(Document& working, const SplitParagraph& step) {
    const Result<Target> target = findParagraph(working, step.block);
    if (!target)
        return target.error();
    const Ref<Paragraph>& old = target.value().node;
    if (const auto checked = checkRange(*old, step.offset, step.offset); !checked)
        return checked.error();
    for (const ParagraphAttrs* attrs : {&step.firstHalf, &step.secondHalf})
        if (const auto checked = checkAttrs(*attrs, step.block); !checked)
            return checked.error();
    if (step.newId == BlockId{} || findNode(working, step.newId))
        return invalid(step.newId, "the new paragraph's ID is none or already used");

    Paragraph first = emptyParagraph(step.block, step.firstHalf);
    append(first, sliceOf(*old, 0, step.offset));
    Paragraph second = emptyParagraph(step.newId, step.secondHalf);
    append(second, sliceOf(*old, step.offset, lengthOf(old->text)));
    const std::array<Block, 2> halves{nodeFor(std::move(first), step.oldFirst),
                                      nodeFor(std::move(second), step.oldSecond)};

    Applied applied{step, JoinParagraphs{step.block, step.newId, attrsOf(*old), old},
                    Mapping::split(step.block, step.offset, step.newId)};
    replaceBlocks(working, target.value().path, 1, halves);
    return applied;
}

Result<Applied> apply(Document& working, const JoinParagraphs& step) {
    const Result<Target> target = findParagraph(working, step.first);
    if (!target)
        return target.error();
    const BlockPath& path = target.value().path;
    const BlockList& siblings = *path.siblings();
    const std::size_t next = path.levels.front().index + 1;
    const auto* neighbour =
        next < siblings.size() ? std::get_if<Ref<Paragraph>>(&siblings.at(next)) : nullptr;
    if (!neighbour || (*neighbour)->id != step.second)
        return invalid(step.second, "the block is not the paragraph after the first one");
    const Ref<Paragraph>& first = target.value().node;
    const Ref<Paragraph>& second = *neighbour;
    if (const auto checked = checkAttrs(step.result, step.first); !checked)
        return checked.error();
    if (!fitsParagraph(first->text.size(), second->text.size()))
        return invalid(step.first, "the paragraph would be too long");

    const std::uint32_t length = lengthOf(first->text);
    Paragraph joined = emptyParagraph(step.first, step.result);
    append(joined, sliceOf(*first, 0, length));
    append(joined, sliceOf(*second, 0, lengthOf(second->text)));
    const Block block = nodeFor(std::move(joined), step.old);

    Applied applied{
        step,
        SplitParagraph{step.first, length, attrsOf(*first), attrsOf(*second), step.second, first, second},
        Mapping::joined(step.first, length, step.second)};
    replaceBlocks(working, path, 2, std::span(&block, 1));
    return applied;
}

} // namespace

Result<Applied> applyStep(Document& working, const Step& step) {
    return std::visit([&working](const auto& each) { return apply(working, each); }, step);
}

} // namespace de
