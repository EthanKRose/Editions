#pragma once

#include "core/model/document.h"
#include "io/docx/docx_reading.h"

namespace de {

// Internal to the .docx importer: reports what is in the document and pages do not show yet, each kind with
// its count: comments, tracked changes of anything but text, footnotes, columns, sections that do not start
// on the next page, and pictures with text around them. What M5 and M6 show goes from here.
void reportNotShown(const Document& document, DocxReading& reading);

} // namespace de
