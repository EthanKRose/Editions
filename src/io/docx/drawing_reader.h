#pragma once

#include "core/model/inline.h"
#include "io/docx/docx_reading.h"
#include "io/docx/xml.h"

namespace de {

// Internal to the .docx importer: a w:drawing that is one picture, in the line or floating. Null for anything
// else, such as a chart or a shape. A picture whose bytes are not in the file, or are damaged, has none; that
// is reported. The whole element stays in `original`, so nothing of it is lost.
Ref<Image> readPicture(const XmlElement& drawing, PartReading& part);

} // namespace de
