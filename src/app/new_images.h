#pragma once

#include "core/base/result.h"
#include "core/base/units.h"
#include "core/edit/editor.h"
#include "core/model/inline.h"

#include <QStringList>

#include <cstddef>
#include <optional>
#include <vector>

class QMimeData;

namespace de {

// The most that a picture may take when it comes into the document.
struct ImageRoom {
    Emu width = 0, height = 0;
};

// A picture from the bytes of a file, in the size that its pixels and its resolution give, or smaller if
// there is no room for that. Fails if it is none that can be shown.
Result<Image> newImage(std::vector<std::byte> bytes, const ImageRoom& room);

// insertImage() for several, one behind the other, as one transaction.
Result<Transaction> insertAll(const EditContext& context, const std::vector<Image>& images);

// Whether there is a picture and no text with it. Looks at the names of the formats only, for which macOS
// does not ask the user.
bool hasPicture(const QMimeData& data);
// The files on this computer. Not those of a network share, where Windows would log in, nor web addresses.
QStringList localFiles(const QMimeData& data);
// The bytes of a picture that another program offers in one of our formats; it can break its word, and then
// they are empty. Nothing if it offers none.
std::optional<std::vector<std::byte>> copiedBytes(const QMimeData& data);

} // namespace de
