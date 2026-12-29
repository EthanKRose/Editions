#pragma once

#include "core/model/document.h"

#include <string>
#include <vector>

namespace de {

// Internal to the check of a written file: what must be the same in the document and in the file. A summary
// has the text of a story, and a sign for each paragraph, row and cell, picture, kept object, note and
// comment. What is in fields does not count, as a save updates it, nor do empty paragraphs right behind a
// table of contents or another field that goes over paragraphs. The stories are found by a rule of its own,
// not with writtenContentOf(), so that a mistake there shows. Formatting is not compared.
struct DocumentSummary {
    std::vector<std::u16string> stories; // the body first, then those that it leads to, sorted
    // Comments without a place in the text. The file can have more of them: one that only something kept
    // refers to, such as a text box, has a place no more after it was opened.
    std::vector<std::u16string> placeless;

    // Whether the file with this summary says all that the document does.
    bool isIn(const DocumentSummary& file) const;
};
// The result of a w:fldSimple that is kept as it is counts as that of a field, or as text: a document can
// have either in the file.
DocumentSummary summaryOf(const Document& document, bool isResultText = false);

} // namespace de
