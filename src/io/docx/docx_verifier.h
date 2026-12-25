#pragma once

#include "core/base/result.h"
#include "core/model/document.h"
#include "io/base/byte_stream.h"
#include "io/base/cancel_token.h"

namespace de {

// Whether a file that DocxExporter made of the document can take the place of the user's (SPEC 8.7, step 3).
// It is read from the start: the archive with every checksum, the characters and relationships of each part
// that we wrote, and the whole with the importer, whose text and tables must be those of the document. What
// fields show is not compared, because a save brings that up to date.
Result<void> verifyDocx(const Document& document, ByteSource& file, const CancelToken& cancel);

} // namespace de
