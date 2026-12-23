#include "core/commands/images.h"

#include "core/base/document_limits.h"
#include "core/commands/cell_selection.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/table_grid.h"
#include "core/model/walk.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>

namespace de {

namespace {

Result<void> checkSize(Emu width, Emu height) {
    if (width <= 0 || height <= 0 || width > maxSaneWidth || height > maxSaneWidth)
        return Error{ErrorCode::InvalidArgument, "a picture cannot have this size", "size of a picture"};
    return {};
}

// The very bytes that a picture of the document has, if they are equal to these.
Blob sharedBytes(const Document& document, const Blob& blob) {
    std::optional<Blob> result;
    for (const Ref<Story>& story : document.stories->all())
        walk(story->blocks, [&](BlockId /*id*/, const Paragraph* paragraph) {
            if (!paragraph || result)
                return;
            for (const InlineObject& object : paragraph->objects)
                if (const auto* image = std::get_if<Ref<Image>>(&object); image && (*image)->blob == blob)
                    result = (*image)->blob;
        });
    return result.value_or(blob);
}

Transaction replaced(const EditContext& context, const SelectedImage& old, Image image, UndoLabel label) {
    if (image == *old.image)
        return {};
    return {{ReplaceObject{old.at.block, old.at.offset, std::make_shared<const Image>(std::move(image))}},
            context.selection,
            label};
}

} // namespace

Result<Transaction> insertImage(const EditContext& context, Image image) {
    constexpr std::uint64_t mostPixels = DocumentLimits().imagePixels;
    if (std::uint64_t{image.pixelWidth} * image.pixelHeight > mostPixels)
        return Error{ErrorCode::LimitExceeded, "pixels of an image: at most " + std::to_string(mostPixels),
                     "insert a picture"};
    if (image.pixelWidth == 0 || image.pixelHeight == 0)
        return Error{ErrorCode::InvalidArgument, "a picture needs pixels", "insert a picture"};
    if (const Result<void> checked = checkSize(image.width, image.height); !checked.ok())
        return checked.error();
    if (std::optional<Result<Transaction>> result =
            inPlaceOfCells(context, [&](const EditContext& first) { return insertImage(first, image); }))
        return *std::move(result);
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    image.altText = legalText(image.altText);
    image.blob = sharedBytes(context.document, image.blob);
    const auto added = std::make_shared<const Image>(std::move(image));
    return replacedBy(context, *range, true,
                      [&added](const Ref<RunProps>& /*look*/) {
                          return InlineSlice{std::u16string(1, objectCharacter), {}, {added}};
                      })
        .finish(UndoLabel::InsertImage);
}

std::optional<SelectedImage> selectedImage(const Document& document, const Selection& selection) {
    const auto& [anchor, head] = selection;
    const std::uint32_t from = std::min(anchor.offset, head.offset);
    if (anchor.block != head.block || std::max(anchor.offset, head.offset) != from + 1)
        return {};
    const Ref<Paragraph> paragraph = findParagraph(document, head.block);
    if (!paragraph || from >= paragraph->text.size() || paragraph->text[from] != objectCharacter)
        return {};
    const auto index = std::count(paragraph->text.begin(), paragraph->text.begin() + from, objectCharacter);
    const auto* image = std::get_if<Ref<Image>>(&paragraph->objects.at(static_cast<std::size_t>(index)));
    return image ? std::optional(SelectedImage{{head.block, from}, *image}) : std::nullopt;
}

Result<Transaction> resizeImage(const EditContext& context, Emu width, Emu height) {
    if (const Result<void> checked = checkSize(width, height); !checked.ok())
        return checked.error();
    const std::optional<SelectedImage> old = selectedImage(context.document, context.selection);
    if (!old)
        return Transaction{};
    Image image = *old->image;
    image.width = width;
    image.height = height;
    return replaced(context, *old, std::move(image), UndoLabel::ResizeImage);
}

Transaction setImageText(const EditContext& context, std::u16string_view text) {
    const std::optional<SelectedImage> old = selectedImage(context.document, context.selection);
    if (!old)
        return {};
    Image image = *old->image;
    image.altText = legalText(text);
    return replaced(context, *old, std::move(image), UndoLabel::ImageText);
}

} // namespace de
