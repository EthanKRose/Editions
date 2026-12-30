#pragma once

#include "core/commands/change_scope.h"
#include "core/commands/draft.h"
#include "core/commands/tables.h"
#include "core/edit/editor.h"
#include "core/edit/step.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace de {

// Internal to src/core/commands: accepts or rejects tracked changes (SPEC 6.5) in one pass over the document,
// whatever their number. Commands make steps of the difference; a slice, which has no history, takes the
// result as it is.

// What is left of a table, not looking into the cells that stay.
struct TableLeft {
    Ref<Table> table; // the very same without a change, null if all rows went
    std::vector<Ref<Row>> goneRows;
    std::vector<Ref<Cell>> goneCells; // from the other rows
    DroppedParagraphs dropped = {};   // from the cells that stay
};
// Steps 1 and 3 of SPEC 6.5. A cell that several deletions marked, of which not all are accepted, stays with
// the mark of one that is open. `ids` is not used up.
TableLeft resolvedTable(const Ref<Table>& table, const ChangeScope& scope, IdSource& ids);

// The properties after rejecting the change that is recorded here: the old ones, but with the structure and
// the widths that there are now.
Ref<TableProps> oldProps(const Table& table);
Ref<RowProps> oldProps(const Row& row);
Ref<CellProps> oldProps(const Cell& cell);

// Takes the resolved changes out of marks, and with a change of formatting that is rejected gives `props` the
// old value. Returns whether what has the marks goes; then the mark for that stays.
bool resolveMarks(Ref<RevisionMarks>& marks, Ref<RunProps>& props, const ChangeScope::Taken& taken,
                  bool isReject);

// Resolves the changes in one document, once. Refers to the scope and the IDs.
class ChangeResolver {
public:
    ChangeResolver(const ChangeScope& scope, IdSource& ids) : scope_(scope), ids_(ids) {}

    // The document afterwards, with all anchors where SPEC 6.1 wants them. Nodes without a change stay
    // shared. With `takesPartners`, a field that loses a marker loses the others too. A body that ended with
    // a table, as that of a slice may, has an empty paragraph if nothing is left.
    Document resolved(const Document& document, bool takesPartners);
    // Where a place in the old document is then.
    Position placeOf(Position old) const;
    // The paragraphs that now end a section which another one did, with that one.
    const std::unordered_map<BlockId, BlockId>& sectionEnds() const { return sectionEnds_; }

private:
    // Text that goes, in the offsets of its paragraph.
    struct Gone {
        std::uint32_t from = 0, to = 0;
        std::uint32_t before = 0; // how much goes before it
    };
    // Where the text of a paragraph is.
    struct Moved {
        std::vector<Gone> gone = {};
        Position start;
    };
    struct Piece {
        Run run;
        bool isGoing = false;
    };
    // A paragraph of the result, and the old ones that are joined in it, the last one first.
    struct Joined {
        ParagraphAttrs attrs;
        std::vector<Ref<Paragraph>> parts;
    };
    class ListBuilder;

    BlockList list(const BlockList& blocks, bool mustStart);
    Ref<Table> table(const Ref<Table>& old);
    template <class Node> void lose(const Node& node); // with all paragraphs in it
    void placeGone(const BlockList& blocks);
    std::vector<AnchorRecord> anchorsIn(const Document& old, const StoryMap& stories) const;

    // The paragraph without what goes. Its end keeps the mark if that goes. The record of what was changed
    // with the end before it, `linked`, is left for when that goes.
    Ref<Paragraph> withoutChanges(const Ref<Paragraph>& old, const RevisionInfo* linked, bool& isEndGoing);
    InlineSlice savedResult(const InlineSlice& old, bool isInRange) const;
    std::vector<Piece> piecesOf(const std::u16string& text, const std::vector<Run>& runs,
                                std::vector<InlineObject>& objects, const ChangeScope::Part& part) const;
    static InlineSlice leftOf(const std::u16string& text, const std::vector<Piece>& pieces,
                              const std::vector<InlineObject>& objects, std::vector<Gone>* gone);
    Block finished(const Joined& joined);

    const ChangeScope& scope_;
    IdSource& ids_;
    std::set<PairId> broken_;                  // fields that go with a marker of theirs
    std::unordered_map<BlockId, Moved> moved_; // paragraphs that changed
    std::unordered_set<BlockId> lost_;         // paragraphs that went with all around them
    std::unordered_set<BlockId> removed_; // paragraphs that went because they were empty, and are in moved_
    std::unordered_map<BlockId, Position> instead_; // the places in the old document that stand for these
    std::unordered_map<BlockId, BlockId> next_;     // the first paragraph behind them that is left
    std::unordered_map<BlockId, BlockId> sectionEnds_;
    bool hasMovedCells_ = false; // so that paragraphs that are left can have another order
};

} // namespace de
