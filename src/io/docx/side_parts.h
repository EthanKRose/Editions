#pragma once

#include "io/docx/part_writing.h"

#include <optional>
#include <string>
#include <string_view>

namespace de {

// Internal to the .docx exporter: the parts beside the main one. `main` gets the relationships to them. What
// has no content is written only if the original file has such a part. One that is damaged stays as it is as
// long as there is nothing to put into it.

void writeStyles(PartWriting& main);
void writeNumbering(PartWriting& main);
void writeHeaders(DocxWriting& document); // and footers, that a section refers to
// The IDs in the original part, which new notes must not get. Before anything refers to a note.
void useNoteIds(DocxWriting& document);
// Those that the body refers to. Returns whether the part is new, so that w:settings must name its
// separators.
bool writeNotes(PartWriting& main);
void writeComments(PartWriting& main); // with the parts beside them
// Endnotes stay as they are in the file, but for those whose number is gone.
void removeEndnotes(DocxWriting& document);
// The people whose comments are gone and whom nothing else names. After all other parts.
void removePeople(DocxWriting& document);

// Only what we own is changed in the original one (SPEC 8.2).
void writeSettings(PartWriting& main, bool hasNewSeparators);
// docProps/core.xml, and docProps/app.xml for a new document.
void writeProperties(DocxWriting& document);
void removeSignatures(DocxWriting& document);
// Parts that something in the file led to and nothing leads to any more, such as those of a deleted chart.
void removeUnused(DocxWriting& document);

// The name of the part beside the main one that is to be written, with such a root as w:styles. None if there
// is nothing to put into it and no original, or a damaged one, which stays as it is.
std::optional<std::string> partFor(DocxWriting& document, std::string_view relationship,
                                   std::string_view newName, std::string_view root, bool hasContent);
std::string wordType(std::string_view kind);           // application/vnd...wordprocessingml.styles+xml
std::string officeRelationship(std::string_view kind); // http://.../officeDocument/2006/relationships/styles

} // namespace de
