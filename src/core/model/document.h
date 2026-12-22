#pragma once

#include "core/base/units.h"
#include "core/model/anchors.h"
#include "core/model/comments.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"
#include "core/style/numbering.h"
#include "core/style/stylesheet.h"

#include <span>
#include <vector>

namespace de {

class OpcPackage; // in src/io; core only passes the pointer on

// All stories of a document, sorted by ID. Immutable.
class StoryMap {
public:
    StoryMap() = default;
    explicit StoryMap(std::vector<Ref<Story>> stories);

    std::span<const Ref<Story>> all() const { return stories_; }
    Ref<Story> find(StoryId id) const; // null if there is none
    Ref<Story> body() const;           // null only in an invalid document

private:
    std::vector<Ref<Story>> stories_;
};
bool operator==(const StoryMap&, const StoryMap&);

// Document-wide settings that Editions owns; the other ones stay in the original package.
struct DocSettings {
    Emu defaultTabStop = fromTwips(720);
    bool evenAndOddHeaders = false;
    bool trackChanges = false; // as in the file; the live switch belongs to the editor (SPEC 5.3)
    NoteNumbering footnotes;
    UnknownProps unknown = {}; // of the document element itself, such as w:background

    friend bool operator==(const DocSettings&, const DocSettings&) = default;
};

// An ID that this process has not handed out before. For any thread.
DocumentId newDocumentId();

// One version of a document. Immutable parts behind shared pointers, so a copy is a cheap snapshot that any
// thread may read. Only `original` may be null.
struct Document {
    Ref<StoryMap> stories = emptyOf<StoryMap>();
    Ref<StyleSheet> styles = emptyOf<StyleSheet>();
    Ref<Numbering> numbering = emptyOf<Numbering>();
    Ref<AnchorTable> anchors = emptyOf<AnchorTable>();
    Ref<CommentTable> comments = emptyOf<CommentTable>();
    Ref<DocSettings> settings = emptyOf<DocSettings>();
    Ref<SectionProps> finalSection = emptyOf<SectionProps>();
    Ref<OpcPackage> original; // null unless opened from .docx; compared by pointer
    // Tells the versions of one document from those of others, as a paste must (SPEC 5.5): every copy, so
    // every later version too, has the same one. Never saved, and no part of equality.
    DocumentId id = newDocumentId();
};
bool operator==(const Document&, const Document&); // deep, block IDs included; not `id`

// Deep equality in which block IDs may differ as long as they correspond one to one, anchors included. It
// always walks both documents.
bool equalIgnoringBlockIds(const Document& a, const Document& b);

} // namespace de
