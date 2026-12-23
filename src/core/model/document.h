#pragma once

#include "core/base/units.h"
#include "core/model/anchors.h"
#include "core/model/comments.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"
#include "core/style/numbering.h"
#include "core/style/stylesheet.h"

#include <cstddef>
#include <iterator>
#include <span>
#include <vector>

namespace de {

class OpcPackage; // in src/io; core only passes the pointer on

// All stories of a document, sorted by ID. Immutable. Versions of a document that differ only in the body
// share the list of the others: each key makes a new version, and each of thousands of notes is a story.
class StoryMap {
public:
    // Goes through the stories in the order of their IDs. Must not outlive the map.
    class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = Ref<Story>;
        using difference_type = std::ptrdiff_t;
        using pointer = const Ref<Story>*;
        using reference = const Ref<Story>&;

        Iterator() = default;
        Iterator(const StoryMap& map, std::size_t index) : map_(&map), index_(index) {}
        reference operator*() const { return (*map_)[index_]; }
        Iterator& operator++() {
            ++index_;
            return *this;
        }
        Iterator operator++(int) {
            const Iterator old = *this;
            ++index_;
            return old;
        }
        friend bool operator==(const Iterator&, const Iterator&) = default;

    private:
        const StoryMap* map_ = nullptr;
        std::size_t index_ = 0;
    };

    StoryMap() = default;
    explicit StoryMap(std::vector<Ref<Story>> stories);

    const StoryMap& all() const { return *this; } // it is a range of them itself
    Iterator begin() const { return {*this, 0}; }
    Iterator end() const { return {*this, size()}; }
    std::size_t size() const { return rest_->size() + (body_ ? 1U : 0U); }
    const Ref<Story>& operator[](std::size_t index) const {
        if (body_ && index == bodyIndex_)
            return body_;
        return (*rest_)[body_ && index > bodyIndex_ ? index - 1 : index];
    }

    Ref<Story> find(StoryId id) const;        // null if there is none
    Ref<Story> body() const { return body_; } // null only in an invalid document

    // This map with a story in the place of the one with its ID, if there is one. Null removes that. Takes no
    // longer with more stories if both are the body.
    StoryMap with(StoryId id, const Ref<Story>& story) const;
    // Whether the other one, a version of the same document, has the very same stories but for the body.
    // False if that cannot be told quickly.
    bool differsOnlyInBody(const StoryMap& other) const;

private:
    Ref<Story> body_;
    std::size_t bodyIndex_ = 0;                                              // its place among all
    Ref<std::vector<Ref<Story>>> rest_ = emptyOf<std::vector<Ref<Story>>>(); // sorted by ID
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
