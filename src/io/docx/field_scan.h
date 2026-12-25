#pragma once

#include "io/docx/docx_reading.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace de {

// Internal to the .docx importer: which form each field of a story takes in the model (SPEC 4.6). That
// depends on how the field ends, so the story is gone through once before it is read.

enum class FieldForm : std::uint8_t {
    Pieces,   // unfinished or crossing a w:fldSimple: each part is an opaque object of its own
    Field,    // a Field
    Link,     // the result with a link
    Contents, // a FieldBlock
    Whole,    // one opaque object
    Markers,  // three opaque objects that belong together, with the result between them
    Loose,    // the same, and each piece of the code between begin and separate is one too
};

struct FieldPlan {
    FieldForm form = FieldForm::Pieces;
    std::u16string instruction; // of a Field, Link or Contents; legal text
    XmlElement begin;           // w:fldChar, or w:fldSimple
    XmlElement separate, end;   // perhaps none; both none for w:fldSimple
};

struct FieldPlans {
    struct ContentsPlan {
        const void* last = nullptr; // the ID of its last element, a sibling of its first paragraph
        std::size_t field = 0;
    };

    std::vector<FieldPlan> fields;
    std::unordered_map<const void*, std::size_t> parts;   // the ID of w:fldChar and w:fldSimple to the field
    std::unordered_map<const void*, ContentsPlan> blocks; // by the ID of the first paragraph

    const FieldPlan* find(const XmlElement& part) const; // null if it belongs to no field
};

// Of the blocks in a story. `isBody`: sections can end in it. Refuses fields that are nested too deeply.
FieldPlans planFields(const XmlElement& story, bool isBody, DocxReading& document);

} // namespace de
