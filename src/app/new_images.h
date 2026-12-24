#pragma once

#include "core/base/result.h"
#include "core/base/units.h"
#include "core/edit/editor.h"
#include "core/model/inline.h"

#include <QStringList>

#include <cstddef>
#include <optional>
#include <stop_token>
#include <vector>

class QMimeData;

namespace de {

// So that very many photos at once cannot take all the memory. As much as a document may have.
inline constexpr std::size_t mostInsertedBytes = std::size_t{1024} * 1024 * 1024;

// The most that a picture may take when it comes into the document.
struct ImageRoom {
    Emu width = 0, height = 0;
};

// New pictures in the size that their pixels and their resolution give, and the names of those that are none
// or cannot be shown.
struct NewImages {
    std::vector<Image> images;
    QStringList refused;
};
// Both can take seconds and are for a worker. What they give after a stop is requested is of no use.
// Links that lead to a network share are refused, unless the user has chosen the files in a dialog.
// A file that is more than what is left of `mostBytes` for all of them is refused too.
NewImages readImages(const QStringList& files, bool areChosen, const std::stop_token& stop,
                     std::size_t mostBytes = mostInsertedBytes);
NewImages imageFrom(std::vector<std::byte> bytes, const QString& name);

// Makes it smaller if there is no room for it.
void fitInto(Image& image, const ImageRoom& room);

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
