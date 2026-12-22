#pragma once

#include "core/commands/slice.h"
#include "core/model/document.h"

#include <optional>

namespace de {

// Internal to prepare_slice.cpp: the content of a slice with one paragraph as its body, for a place where no
// paragraph can end. Ends of paragraphs become line breaks, that of the last one if it is selected; tables
// become text with a tab after each cell and a line break after each row. The anchors go with the text.
// Counts what cannot be in a line. Nothing if the text is too long for a paragraph.
std::optional<Document> asOneLine(const Document& content, bool isEndSelected, DropReport& dropped);

} // namespace de
