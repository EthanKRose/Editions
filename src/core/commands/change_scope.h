#pragma once

#include "core/commands/resolve_revisions.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"
#include "core/model/revisions.h"

#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace de {

// Internal to src/core/commands: which tracked changes of a document are resolved, and how. Holds IDs and
// values only, but for the RevisionInfo that it compares by pointer.
class ChangeScope {
public:
    // All changes, whatever the document.
    explicit ChangeScope(Resolution resolution) : resolution_(resolution) {}
    // Those that the filter means, and those that go with them. Nothing if its range is not in one story.
    static std::optional<ChangeScope> of(const Document& document, const RevisionFilter& filter,
                                         Resolution resolution);

    bool isReject() const { return resolution_ == Resolution::Reject; }

    // What the range has of a paragraph.
    struct Part {
        std::uint32_t from = 0, to = std::numeric_limits<std::uint32_t>::max(); // of the text
        bool isEnd = true;                                                      // the end of the paragraph
        bool isTouched = true;
    };
    Part partOf(BlockId paragraph) const;
    // Whether the range has all text of a row or cell, and so its last paragraph end too, or touches a table,
    // row or cell.
    bool covers(BlockId node) const { return !filter_.range || covered_.contains(node); }
    bool touches(BlockId node) const { return !filter_.range || touched_.contains(node); }
    // Whether it touches the end of the body.
    bool touchesFinalSection() const { return hasFinalSection_; }

    // Which of the changes are resolved, for something that is in the range or not.
    struct Taken {
        bool inserted = false, deleted = false, formatted = false;
    };
    Taken taken(const Ref<RevisionMarks>& marks, bool isInRange) const;
    // The same for the end of a paragraph.
    Taken takenAtEnd(const Paragraph& paragraph) const;
    // The same for a change of properties.
    bool takesRecord(const Ref<RevisionInfo>& info, bool isInRange) const;
    bool takesRecord(const Paragraph& paragraph) const;

private:
    struct Reach;
    template <class Node> Reach reachOf(const Node& node);
    Reach reachOf(const Paragraph& paragraph);
    Reach reachOf(const BlockList& blocks);
    void collect(const BlockList& blocks);
    void collect(const Ref<RevisionMarks>& marks, const Taken& taken);
    bool isLinked(const Paragraph& paragraph, const Ref<RevisionInfo>& info) const;

    Resolution resolution_;
    RevisionFilter filter_ = {};
    std::unordered_map<BlockId, Part> parts_ = {}; // of the paragraphs in the range
    std::unordered_set<BlockId> covered_ = {}, touched_ = {};
    bool hasFinalSection_ = true;
    std::set<MoveId> moves_ = {};           // of which any half is meant
    std::unordered_set<BlockId> ends_ = {}; // inserted with a change of the next paragraph that is meant
    std::unordered_map<BlockId, Ref<RevisionInfo>> records_ = {}; // and that change, if the end is meant
};

} // namespace de
