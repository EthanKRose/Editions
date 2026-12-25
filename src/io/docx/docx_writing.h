#pragma once

#include "core/model/document.h"
#include "io/base/exporter.h"
#include "io/docx/docx_reading.h"
#include "io/docx/opc_package.h"
#include "io/docx/prop_writing.h"
#include "io/docx/property_rules.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace de {

// Internal to the .docx exporter: one document while it is written, shared by the writers of its parts. It
// ends with the exception ReadingStopped, too, which DocxExporter::write() catches.
class DocxWriting {
public:
    DocxWriting(const Document& written, const ExportContext& around, const CancelToken& stop);

    const Document& document;
    const ExportContext& context;
    const CancelToken& cancel;
    LossReport report;
    OpcPackage
        package; // what becomes the file: the original one, or a new one, with the parts written so far
    bool isNew;  // there is no original
    PropWriting props;

    void add(LossSeverity severity, LossCode code, std::string_view detail);
    void checkStop() const;                        // throws if the user cancelled. Called for each block
    static void check(const Result<void>& result); // throws its error

    // The w:id of a change, a move or a bookmark. They count anew in each file.
    std::string newId() { return std::to_string(nextId_++); }

    // The element of these properties, made once for each object.
    template <class P, auto Rules> const PropDraft& draftOf(const Ref<P>& from) {
        const auto known = drafts_.find(from.get());
        if (known != drafts_.end())
            return known->second.draft;
        PropDraft draft(props, "x", &placeIn<Rules>);
        props.fill<P, Rules>(draft, *from);
        return drafts_.emplace(from.get(), Kept{from, std::move(draft)}).first->second.draft;
    }

    // ---- Anchors ----

    struct AnchorEnd {
        std::uint32_t offset = 0;
        bool isStart = false;
        std::size_t anchor = 0; // its place in the table
    };
    struct AnchorsHere {
        std::vector<AnchorEnd> ends;       // of ranges, by offset; at one offset the ends first
        std::vector<std::size_t> controls; // of content controls and the like
    };
    // Of a paragraph.
    const AnchorsHere& anchorsIn(BlockId block) const;
    const std::string& idOf(std::size_t anchor); // the w:id of its two markers

    // ---- Comments and notes ----

    // Those of the thread, the first one first.
    std::span<const Comment* const> threadOf(CommentId root) const;
    const std::string& idOf(const Comment& comment) const { return commentIds_.at(comment.id); }
    const std::string& idOfNote(const NoteRef& reference); // which is then written
    // Whether a reference gives it a mark of its own, which stands in its text too.
    bool hasOwnMark(StoryId note) const { return ownMarks_.contains(note); }
    void useNoteIds(std::span<const std::string> ids); // of the original part. Before the first note
    const std::vector<StoryId>& notes() const { return notes_; }
    // Whether something that is kept mentions the comment or the note with this ID, such as a text box.
    bool isMentioned(std::string_view element, std::string_view id) const;

    // ---- Moves ----

    // Whether both halves are there. Half a move is an ordinary change.
    bool isWhole(MoveId move) const;

    // ---- Parts ----

    // A name that no part has, such as word/header3.xml.
    std::string newPartName(std::string_view start, std::string_view end) const;
    // That of the header or footer, which is then written once.
    std::string partOf(const Story& story);
    const std::map<StoryId, std::string>& headers() const { return storyParts_; } // that something asked for
    // The part with these bytes. An empty name if there is none.
    std::string mediaOf(const Blob& blob, std::string_view preferred);
    void setPart(const std::string& name, std::string contentType, std::string_view bytes);
    // The part that the main one has a relationship of this type to, such as that of the styles. The name is
    // that of the original part or the given one. Null: there is no such part yet.
    struct Beside {
        std::string name;
        const Part* original = nullptr;
    };
    Beside besideMain(std::string_view type, std::string_view newName) const;
    const std::string& mainName() const { return mainName_; }

    // For the root of every part with text: what the original ones declare, which kept content may need, and
    // what we use.
    void writeRoot(XmlWriter& out, std::string_view name) const;

    const std::vector<NamespaceBinding>& namespaces() const { return namespaces_; } // of such a root

    // Renumbers the IDs of drawings and content controls in kept XML that something else in the document has
    // already. Returns whether there was one.
    bool makeIdsUnique(const XmlElement& kept);
    std::string newDrawingId();

private:
    struct Kept {
        std::shared_ptr<const void> owner; // so that no other object gets its address
        PropDraft draft;
    };

    void indexAnchors();
    void indexMoves();
    void indexMentions();
    void indexComments();
    void indexNamespaces();

    std::string mainName_;
    std::uint64_t nextId_ = 0;
    std::unordered_map<const void*, Kept> drafts_;
    std::unordered_map<BlockId, AnchorsHere> anchors_;
    std::unordered_map<std::size_t, std::string> anchorIds_;
    std::unordered_map<CommentId, std::vector<const Comment*>> threads_;
    std::unordered_map<CommentId, std::string> commentIds_;
    std::vector<StoryId> notes_;
    std::unordered_map<StoryId, std::string> noteIds_;
    std::unordered_map<StoryId, std::string> keptNoteIds_;
    std::set<std::string> usedNotes_{"-1", "0"}; // the separators of a new document
    std::uint64_t lastNote_ = 1;
    bool areNotesIndexed_ = false;
    std::unordered_set<StoryId> ownMarks_;
    std::set<std::string> mentions_; // such as "commentReference 3"
    std::unordered_set<MoveId> wholeMoves_;
    std::map<StoryId, std::string> storyParts_;
    std::set<std::string> takenParts_; // of a header or footer that is written, by partKey()
    std::map<std::pair<std::uint64_t, std::uint32_t>, std::vector<std::string>> media_; // by size and CRC
    std::unordered_map<const std::byte*, std::string> knownMedia_;
    std::vector<NamespaceBinding> namespaces_;
    std::string ignorable_;
    std::unordered_set<std::string> drawingIds_, controlIds_;
    std::uint64_t lastDrawing_; // of the new ones, which must not take that of a drawing that comes later
};

} // namespace de
