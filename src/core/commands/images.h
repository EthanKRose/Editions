#pragma once

#include "core/base/result.h"
#include "core/base/units.h"
#include "core/edit/editor.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"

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

} // namespace de
