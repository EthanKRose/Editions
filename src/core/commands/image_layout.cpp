#include "core/commands/images.h"

#include "core/commands/draft.h"
#include "core/commands/table_grid.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

// Where pictures are on the page, and which is in front of which.

namespace de {

namespace {

// Of a picture beside which there is text, as Word makes it.
constexpr Emu besideText = fromPoints(9);

Error refusal(const char* message) {
    return {ErrorCode::InvalidArgument, message, "change the layout of a picture"};
}

struct Selected {
    SelectedImage image;
    BlockPath path; // of its paragraph
};
Result<Selected> selected(const EditContext& context) {
    std::optional<SelectedImage> image = selectedImage(context.document, context.selection);
    std::optional<BlockPath> path = image ? findNode(context.document, image->at.block) : std::nullopt;
    if (!path)
        return refusal("no picture is selected");
    return Selected{*std::move(image), *std::move(path)};
}

ReplaceObject withLayout(const Image& old, Position at, const ImageLayout& layout) {
    Image image = old;
    image.layout = layout;
    return {at.block, at.offset, std::make_shared<const Image>(std::move(image))};
}

Result<Transaction> given(const EditContext& context, const Selected& old, const ImageLayout& layout) {
    if (layout) {
        const StoryKind kind = old.path.story->kind;
        if (kind == StoryKind::Footnote || kind == StoryKind::Comment)
            return refusal("a picture in a note or a comment stays in the line");
        for (const Emu offset : {layout->horizontal.offset, layout->vertical.offset})
            if (offset < -maxSaneWidth || offset > maxSaneWidth)
                return refusal("a picture cannot be this far away");
        for (const Emu distance :
             {layout->distanceTop, layout->distanceBottom, layout->distanceLeft, layout->distanceRight})
            if (distance < 0 || distance > maxSaneWidth)
                return refusal("a picture cannot be this far away");
    }
    if (old.image.image->layout == layout)
        return Transaction{};
    return Transaction{
        {withLayout(*old.image.image, old.image.at, layout)}, context.selection, UndoLabel::ImageWrap};
}

struct Floating {
    Position at;
    Ref<Image> image;
    FloatLayout layout; // of the image

    std::uint32_t order() const { return layout.stackOrder; }
};
// The pictures of the story that are not in the line, as the text goes.
std::vector<Floating> floatingOf(const Story& story) {
    std::vector<Floating> result;
    walk(story.blocks, [&result](BlockId id, const Paragraph* paragraph) {
        if (!paragraph)
            return;
        std::size_t at = 0;
        for (const InlineObject& object : paragraph->objects) {
            at = paragraph->text.find(objectCharacter, at);
            if (const auto* image = std::get_if<Ref<Image>>(&object); image && (*image)->layout)
                result.push_back({{id, static_cast<std::uint32_t>(at)}, *image, *(*image)->layout});
            ++at;
        }
    });
    return result;
}

// Where Word shows a picture that is alone in such a paragraph. Its margins are the left and right ones.
std::optional<FloatAlignment> alignmentOf(const Document& document, const BlockPath& path) {
    const auto& paragraph = std::get<Ref<Paragraph>>(path.levels.front().node);
    if (paragraph->text.size() != 1)
        return {};
    const Ref<ParagraphProps> props = StyleResolver().paragraph(document, paragraph->props, tablePlace(path));
    const Alignment alignment = props->alignment.value_or(Alignment::Start);
    if (alignment == Alignment::Center)
        return FloatAlignment::Center;
    const bool isAtEnd = alignment == Alignment::End;
    return isAtEnd != props->rightToLeft.value_or(false) ? std::optional(FloatAlignment::End) : std::nullopt;
}

} // namespace

Result<Transaction> setImageLayout(const EditContext& context, const ImageLayout& layout) {
    const Result<Selected> old = selected(context);
    return old ? given(context, old.value(), layout) : old.error();
}

Result<Transaction> wrapImage(const EditContext& context, WrapMode wrap,
                              const std::optional<ImagePlace>& now) {
    const Result<Selected> found = selected(context);
    if (!found)
        return found.error();
    const Selected& old = found.value();
    FloatLayout layout;
    if (old.image.image->layout) {
        layout = *old.image.image->layout;
    } else {
        layout.distanceLeft = layout.distanceRight = besideText;
        if (now) {
            layout.horizontal.offset = now->x;
            layout.vertical.offset = now->y;
        } else {
            layout.horizontal.alignment = alignmentOf(context.document, old.path);
        }
        for (const Floating& each : floatingOf(*old.path.story))
            if (each.order() >= layout.stackOrder)
                layout.stackOrder = std::max(each.order(), each.order() + 1); // the highest stays that
    }
    layout.wrap = wrap;
    return given(context, old, layout);
}

Result<Transaction> orderImage(const EditContext& context, StackMove move) {
    const Result<Selected> found = selected(context);
    if (!found)
        return found.error();
    const SelectedImage& chosen = found.value().image;
    if (!chosen.image->layout)
        return refusal("a picture in the line has no other in front of it or behind it");

    const bool isBehind = chosen.image->layout->wrap == WrapMode::Behind;
    std::vector<Floating> stack = floatingOf(*found.value().path.story);
    std::erase_if(stack, [isBehind](const Floating& each) {
        return (each.layout.wrap == WrapMode::Behind) != isBehind;
    });
    std::ranges::stable_sort(stack, {}, &Floating::order);
    const auto own = std::ranges::find(stack, chosen.at, &Floating::at);
    if (own == stack.end() ||
        own == (move == StackMove::ToFront || move == StackMove::Forward ? stack.end() - 1 : stack.begin()))
        return Transaction{};

    std::vector<std::uint32_t> orders; // the same ones, but no two that are equal
    orders.reserve(stack.size());
    for (const Floating& each : stack)
        orders.push_back(orders.empty() ? each.order() : std::max(each.order(), orders.back() + 1));
    if (std::ranges::adjacent_find(orders, std::ranges::greater_equal()) != orders.end())
        for (std::size_t i = 0; i < orders.size(); ++i) // at the highest number there was no room
            orders[i] = static_cast<std::uint32_t>(i);

    switch (move) {
    case StackMove::ToFront:
        std::rotate(own, own + 1, stack.end());
        break;
    case StackMove::Forward:
        std::iter_swap(own, own + 1);
        break;
    case StackMove::Backward:
        std::iter_swap(own, own - 1);
        break;
    case StackMove::ToBack:
        std::rotate(stack.begin(), own, own + 1);
        break;
    }
    Transaction result{{}, context.selection, UndoLabel::ImageOrder};
    for (std::size_t i = 0; i < stack.size(); ++i) {
        FloatLayout layout = stack[i].layout;
        if (layout.stackOrder == orders[i])
            continue;
        layout.stackOrder = orders[i];
        result.steps.emplace_back(withLayout(*stack[i].image, stack[i].at, layout));
    }
    return result;
}

} // namespace de
