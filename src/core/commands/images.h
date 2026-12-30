#pragma once

#include "core/base/result.h"
#include "core/base/units.h"
#include "core/edit/editor.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace de {

// Pictures (SPEC 5.5). See text.h for what holds for all commands.

// Puts the picture in the place of the selection, with the caret behind it. The caller has decoded it, and
// says how many pixels it has. It shares its bytes with a picture of the document that has the same ones.
// Refuses more pixels than DocumentLimits allows, and a size that is nothing or beyond any page.
Result<Transaction> insertImage(const EditContext& context, Image image);

// The picture that is all that is selected, and its place. Nothing for any other selection.
struct SelectedImage {
    Position at;
    Ref<Image> image; // never null
};
std::optional<SelectedImage> selectedImage(const Document& document, const Selection& selection);

// Give the selected picture another size, or other alternative text. Without one they do nothing. The
// selection stays. Not tracked (SPEC 6.4). A size is refused as in insertImage().
Result<Transaction> resizeImage(const EditContext& context, Emu width, Emu height);
Transaction setImageText(const EditContext& context, std::u16string_view text);

// The commands below are for the selected picture too, whose selection stays, and they are not tracked
// (SPEC 6.4). They refuse any other selection, and a picture with text around it in a note or a comment.

// Puts the picture in the line (nothing, so that position and wrapping go) or on the page, exactly so.
// Refuses lengths beyond any page. A picture on the page moves with its paragraph.
Result<Transaction> setImageLayout(const EditContext& context, const ImageLayout& layout);

// From the left edge of the column and from the top of the paragraph.
struct ImagePlace {
    Emu x = 0, y = 0;
};
// Lets the text flow around the picture so. One on the page keeps the rest of its layout. One in the line
// goes to `now`, where the caller sees it, in front of the others; without that, where its paragraph starts,
// or as the paragraph is aligned if it is alone there.
Result<Transaction> wrapImage(const EditContext& context, WrapMode wrap,
                              const std::optional<ImagePlace>& now = {});

enum class StackMove : std::uint8_t { ToFront, Forward, Backward, ToBack };
// Moves the picture among those of its story that are, as it is, behind the text or not. Refuses one in the
// line. Nothing if it is there already.
Result<Transaction> orderImage(const EditContext& context, StackMove move);

} // namespace de
