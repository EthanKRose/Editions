#include "layout/paragraph_stack.h"

#include <memory>
#include <utility>

namespace de {

std::vector<std::optional<ParagraphBox>> boxesOf(const std::vector<StackedLines>& stack, Emu width,
                                                 bool isInBox, bool isCut) {
    std::vector<std::optional<ParagraphBox>> result(stack.size());
    std::optional<ParagraphBox> below;
    for (std::size_t i = stack.size(); i-- > 0;) { // from the end, as each needs to know the one below
        const std::optional<ParagraphBox> lower = std::exchange(below, std::nullopt);
        const StackedLines& lines = stack[i];
        if (!lines.flow || !hasBox(*lines.flow->props))
            continue;
        const ParagraphProps& props = *lines.flow->props;
        ParagraphBox box = sidesOf(props, width);
        const bool isFirst = i == 0;
        box.goesOn = isFirst ? lines.first > 0 || isInBox : stack[i - 1].isJoined;
        if (!box.goesOn) {
            box.top = props.borderTop.value_or(Border());
            box.rect.y = -roomOf(box.top);
        } else if (isFirst) {
            box.rect.y = -lines.y; // from the top of the region on
        } else {
            box.top = props.borderBetween.value_or(Border());
            box.rect.y = -roomOf(box.top);
        }
        Emu end = 0;
        for (std::size_t line = 0; line < lines.count; ++line)
            end += lines.flow->layout->lines[lines.first + line]->above +
                   lines.flow->layout->lines[lines.first + line]->height;
        const bool isLast = i + 1 == stack.size();
        const bool isOpen = isLast ? isCut || lines.isJoined : lower && lower->goesOn;
        if (!isOpen) {
            box.bottom = props.borderBottom.value_or(Border());
            end += roomOf(box.bottom);
        } else if (lower) {
            end = stack[i + 1].y - lines.y + lower->rect.y;
        }
        box.rect.height = end - box.rect.y;
        result[i] = below = box;
    }
    return result;
}

Emu gapBetween(const ParagraphProps& above, const ParagraphProps& below, bool isJoined) {
    if (!isJoined)
        return spaceBetween(&above, below) + roomOf(above.borderBottom.value_or(Border())) +
               roomOf(below.borderTop.value_or(Border()));
    const Border between = above.borderBetween.value_or(Border()); // with its space on both sides
    return spaceBetween(&above, below) + 2 * roomOf(between) - thicknessOf(between);
}

Ref<Fragment> fragmentOf(BlockId block, const StackedLines& lines, const std::optional<ParagraphBox>& box) {
    const Flow& flow = *lines.flow;
    Fragment result{block, flow.content ? flow.props : nullptr, flow.content, {}, flow.labelLook, box};
    result.lines.reserve(lines.count);
    Emu y = 0;
    for (std::size_t i = 0; i < lines.count; ++i) {
        const Ref<Line>& line = flow.layout->lines[lines.first + i];
        y += line->above;
        result.lines.push_back({y, line});
        y += line->height;
    }
    return std::make_shared<const Fragment>(std::move(result));
}

} // namespace de
