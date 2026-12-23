#include "app/selection_look.h"

#include "core/commands/text.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <variant>

namespace de {

std::pair<Position, Position> endsOf(const Leaves& leaves, const Selection& selection) {
    const auto& [anchor, head] = selection;
    const auto first = std::ranges::find_if(
        leaves.all, [&](const Leaf& leaf) { return leaf.id() == anchor.block || leaf.id() == head.block; });
    const bool isForwards = anchor.block == head.block
                                ? anchor.offset <= head.offset
                                : first == leaves.all.end() || first->id() == anchor.block;
    return isForwards ? std::pair(anchor, head) : std::pair(head, anchor);
}

SelectionLook lookOf(const EditContext& context, const Leaves& leaves) {
    const auto [from, to] = endsOf(leaves, context.selection);
    auto leaf = std::ranges::find(leaves.all, from.block, &Leaf::id);
    if (leaf == leaves.all.end() || !leaf->paragraph)
        return {};

    StyleResolver resolver;
    const Paragraph& first = **leaf->paragraph;
    const Ref<ParagraphProps> props = resolver.paragraph(context.document, first.props, leaf->place);
    SelectionLook result{true, true, true, props->alignment.value_or(Alignment::Start),
                         props->rightToLeft.value_or(false)};
    bool isEmpty = true;
    const auto count = [&](const Paragraph& paragraph, const Ref<RunProps>& direct) {
        const Ref<RunProps> run = resolver.run(context.document, paragraph.props, direct, leaf->place);
        result.bold = result.bold && run->bold.value_or(false);
        result.italic = result.italic && run->italic.value_or(false);
        result.underline =
            result.underline && run->underline && run->underline->style != UnderlineStyle::None;
        isEmpty = false;
    };

    if (from == to) {
        // The command for typing knows how new text looks; so it is asked for a letter.
        const Transaction typed = insertText(context, u"x");
        const auto* step = typed.steps.empty() ? nullptr : std::get_if<ReplaceText>(&typed.steps.back());
        if (step && !step->slice.runs.empty())
            count(first, step->slice.runs.front().props);
    }
    for (; from != to && leaf != leaves.all.end(); ++leaf) {
        if (!leaf->paragraph)
            continue;
        const Paragraph& paragraph = **leaf->paragraph;
        const bool isLast = paragraph.id == to.block;
        const std::uint32_t begin = paragraph.id == from.block ? from.offset : 0;
        const auto end = isLast ? to.offset : static_cast<std::uint32_t>(paragraph.text.size());
        std::uint32_t start = 0;
        for (const Run& run : paragraph.runs) {
            if (start < end && run.end > begin)
                count(paragraph, run.props);
            start = run.end;
        }
        if (paragraph.text.empty() && !isLast) // only its end is selected
            count(paragraph, paragraph.mark.props);
        if (isLast || !(result.bold || result.italic || result.underline))
            break;
    }
    if (isEmpty)
        result.bold = result.italic = result.underline = false;
    return result;
}

} // namespace de
