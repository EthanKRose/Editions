#pragma once

#include "io/base/cancel_token.h"
#include "io/markdown/markdown_importer.h"

#include <QString>

namespace de {

// Reads the pictures that this Markdown file names, on the thread that calls it: only files in its folder or
// below, also after links are followed, and never from the network. They are made small enough for a page of
// a new document.
PictureLoader picturesBeside(const QString& file, const CancelToken& cancel);

} // namespace de
