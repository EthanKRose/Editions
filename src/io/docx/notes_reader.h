#pragma once

#include "io/docx/docx_reading.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace de {

// Internal to the .docx importer: the footnotes of a document, each of which is a story (SPEC 8.3). The
// separators have no place in the model. They stay in the part of the original file.
// Whether a w:footnote is one of the lines above the notes, which are kept. Pages have a line of their own
// there.
bool isSeparator(const XmlElement& note);

class NotesReader {
public:
    // Without a part there are no notes.
    NotesReader(std::unique_ptr<OpenPart> part, DocxReading& document);

    // The story that the reference leads to: a new one, if it is the first to that note.
    StoryId find(const XmlElement& reference);
    // Reads all that were referred to and reports the others. After the body.
    void readStories();

private:
    struct Note {
        XmlElement element; // none, if there is no such note
        std::string id;
        StoryId story;
    };

    DocxReading& document_;
    std::unique_ptr<OpenPart> part_;
    std::vector<Note> notes_;
    std::unordered_map<std::string, std::size_t> byId_; // to notes_
    std::vector<std::size_t> used_;
};

} // namespace de
