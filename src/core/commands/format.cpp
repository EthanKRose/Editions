#include "core/commands/format.h"

#include "core/commands/draft.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace de {

namespace {

// Applies a patch once to each property object, so that runs that share theirs share the result as well.
class SharedPatch {
public:
    explicit SharedPatch(const RunPropsPatch& patch) : patch_(patch) {}

    // The same object if nothing changes. It keeps none of the old ones alive: the document does.
    const Ref<RunProps>& operator()(const Ref<RunProps>& old) {
        const auto [found, isNew] = known_.try_emplace(old.get(), old);
        if (isNew)
            if (RunProps now = patch_.applied(*old); now != *old)
                found->second = std::make_shared<const RunProps>(std::move(now));
        return found->second;
    }

private:
    const RunPropsPatch& patch_;
    std::unordered_map<const RunProps*, Ref<RunProps>> known_;
};

std::optional<SetRuns> formatText(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to,
                                  SharedPatch& patched) {
    SetRuns step{paragraph.id, from, to};
    bool isChanged = false;
    std::uint32_t begin = 0;
    for (const Run& run : paragraph.runs) {
        const std::uint32_t start = std::max(begin, from);
        const std::uint32_t end = std::min(run.end, to);
        begin = run.end;
        if (start >= end)
            continue;
        Run now = run; // with its link and marks
        now.end = end - from;
        now.props = patched(run.props);
        isChanged = isChanged || now.props != run.props;
        step.runs.push_back(std::move(now));
    }
    return isChanged ? std::optional(std::move(step)) : std::nullopt;
}

std::optional<SetBlockAttrs> formatMark(const Paragraph& paragraph, SharedPatch& patched) {
    const Ref<RunProps>& now = patched(paragraph.mark.props);
    if (now == paragraph.mark.props)
        return {};
    ParagraphAttrs attrs = attrsOf(paragraph);
    attrs.mark.props = now;
    return SetBlockAttrs{paragraph.id, attrs};
}

Transaction withSelection(const EditContext& context, std::vector<Step> steps, UndoLabel label) {
    if (steps.empty())
        return {};
    return {std::move(steps), context.selection, label};
}

// Whether the range reaches the empty last paragraph of a story from an earlier one. It is formatted as well:
// no selection can hold more of it.
bool reachesEmptyEnd(const Document& document, const Range& range) {
    return range.from.block != range.to.block && findParagraph(document, range.to.block)->text.empty() &&
           !placeAfter(document, range.to.block);
}

} // namespace

Transaction applyRunProps(const EditContext& context, const RunPropsPatch& patch) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    const auto& [from, to] = *range;
    SharedPatch patched(patch);
    if (range->isEmpty()) {
        const Ref<Paragraph> paragraph = findParagraph(context.document, from.block);
        Transaction result;
        if (paragraph->text.empty())
            if (const std::optional<SetBlockAttrs> step = formatMark(*paragraph, patched))
                result = withSelection(context, {*step}, UndoLabel::CharacterFormat);
        // In an empty paragraph the mark is enough, unless something was chosen before it became empty.
        if (context.typingProps)
            result.typingProps = patched(context.typingProps);
        else if (!paragraph->text.empty())
            result.typingProps = patched(newRunAt(*paragraph, from.offset, from.offset).props);
        return result;
    }

    const bool isEndIncluded = reachesEmptyEnd(context.document, *range);
    std::vector<Step> steps;
    for (const Paragraph* paragraph : paragraphsIn(context.document, *range)) {
        const bool isLast = paragraph->id == to.block;
        const std::uint32_t start = paragraph->id == from.block ? from.offset : 0;
        const auto end = isLast ? to.offset : static_cast<std::uint32_t>(paragraph->text.size());
        if (const std::optional<SetRuns> step = formatText(*paragraph, start, end, patched))
            steps.emplace_back(*step);
        if (!isLast || isEndIncluded)
            if (const std::optional<SetBlockAttrs> step = formatMark(*paragraph, patched))
                steps.emplace_back(*step);
    }
    return withSelection(context, std::move(steps), UndoLabel::CharacterFormat);
}

Transaction changeParagraphs(const EditContext& context, UndoLabel label, const ChangeParagraph& change) {
    std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    const bool isEndLeftOut = range->to.offset == 0 && range->from.block != range->to.block &&
                              !reachesEmptyEnd(context.document, *range);
    std::vector<Step> steps;
    for (const Paragraph* paragraph : paragraphsIn(context.document, *range)) {
        if (isEndLeftOut && paragraph->id == range->to.block)
            continue;
        std::optional<ParagraphProps> now = change(*paragraph);
        if (!now || *now == *paragraph->props)
            continue;
        ParagraphAttrs attrs = attrsOf(*paragraph);
        attrs.props = std::make_shared<const ParagraphProps>(std::move(*now));
        steps.emplace_back(SetBlockAttrs{paragraph->id, std::move(attrs)});
    }
    return withSelection(context, std::move(steps), label);
}

Transaction applyParagraphProps(const EditContext& context, const ParagraphPropsPatch& patch) {
    return changeParagraphs(context, UndoLabel::ParagraphFormat,
                            [&patch](const Paragraph& paragraph) { return patch.applied(*paragraph.props); });
}

Result<Transaction> applyStyle(const EditContext& context, const StyleId& id) {
    const Ref<Style> style = context.document.styles->find(id);
    if (style && style->kind == StyleKind::Character)
        return applyRunProps(context, RunPropsPatch().set(&RunProps::style, id));
    if (!style || style->kind != StyleKind::Paragraph)
        return Error{ErrorCode::InvalidArgument, "there is no such paragraph or character style", id};
    return changeParagraphs(context, UndoLabel::ParagraphStyle, [&id](const Paragraph& paragraph) {
        ParagraphProps now;
        now.style = id;
        now.unknown = paragraph.props->unknown;
        return now;
    });
}

} // namespace de
