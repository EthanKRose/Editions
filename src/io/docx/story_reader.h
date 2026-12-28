#pragma once

#include "core/model/nodes.h"
#include "io/docx/docx_reading.h"
#include "io/docx/field_scan.h"
#include "io/docx/inline_builder.h"
#include "io/docx/range_markers.h"
#include "io/docx/revision_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace de {

// Internal to the .docx importer: the blocks of one story and all that is in them, with the repairs of
// SPEC 8.3. Recursive, but never deeper than DocumentLimits::blockNesting for blocks, and the same again for
// wrappers in a paragraph.
class StoryReader {
public:
    StoryReader(PartReading& part, StoryKind kind) : part_(part), document_(part.document), kind_(kind) {}

    // Of an element such as w:body or w:hdr, without the w:sectPr at the end of a body. Once.
    // The caller reads the attributes of a note or a comment.
    BlockList read(const XmlElement& story);
    // The look of the number that stood in front of the text of a note. Null: there was none. After read().
    const Ref<RunProps>& numberLook() const { return numberLook_; }

private:
    // Where a list of blocks is.
    struct Place {
        std::size_t depth = 0;      // in how many tables and wrappers
        bool maySectionEnd = false; // only in the body and in wrappers there
    };

    // story_reader.cpp
    std::vector<Block> readBlocks(const std::vector<XmlElement>& elements, Place place,
                                  const XmlElement& owner);
    Block readWrapper(const XmlElement& element, Place place);
    Block opaqueBlock(const XmlElement& element);
    Ref<Paragraph> emptyParagraph();
    void checkDepth(std::size_t depth) const; // before something is put at this depth

    static bool isMarker(const XmlElement& element);
    Position placeOf(const XmlElement& marker);                // which is in a paragraph
    void readMarker(const XmlElement& marker, bool isBetween); // blocks, rows or cells

    // table_reader.cpp
    struct TableParts {
        Place inCell;
        std::vector<Ref<OpaqueXml>> shells; // around what is read now, outermost first
        std::vector<Ref<Row>> rows;
    };
    struct RowParts {
        Place inCell;
        std::vector<Ref<OpaqueXml>> shells;
        std::vector<Cell> cells;
        bool isMerging = false; // the last cell goes on in the next one that says so
    };
    Block readTable(const XmlElement& element, Place place);
    Ref<Table> repaired(Table table);
    void readRows(const std::vector<XmlElement>& elements, TableParts& table, const XmlElement& owner);
    void readRow(const XmlElement& element, TableParts& table);
    void readCells(const std::vector<XmlElement>& elements, RowParts& row, const XmlElement& owner);
    void readCell(const XmlElement& element, RowParts& row);
    template <class Read, class Count>
    void readShell(const XmlElement& element, std::vector<Ref<OpaqueXml>>& shells, const Read& read,
                   const Count& count);
    void readBetween(const XmlElement& element);

    // paragraph_reader.cpp
    Ref<Paragraph> readParagraph(const XmlElement& element, Place place);
    ParagraphLook readLook(const XmlElement& element, Place place); // of w:pPr, or none
    ParagraphLook readLookOf(const XmlElement& element, std::initializer_list<std::string_view> others);
    void readInline(const XmlElement& element, std::size_t depth);
    void readLink(const XmlElement& element, std::size_t depth);
    void readInlineWrapper(const XmlElement& element, std::size_t depth);
    void readRun(const XmlElement& element);
    // What can be in a run and has a place in the model only in some stories. False: it is kept.
    bool readMention(const XmlElement& element, const Run& look);
    bool readSign(const XmlElement& element, const Run& look); // w:sym. False: it names no character
    void readBreak(const XmlElement& element, const Run& look);
    void addOpaque(const XmlElement& element, const Run& look, bool isInRun);
    Run lookOf(const RunLook& own) const; // of a run here: with the changes and the link that it is in

    // field_reader.cpp: the forms of FieldPlan
    struct ActiveField { // a Field or a Link that is read now
        const FieldPlan* plan = nullptr;
        InlineBuilder outer; // what is before a Field
        Run look;            // of its begin
        Ref<Link> link;      // around it
    };
    struct KeptCode { // of a field that is kept, up to now
        const FieldPlan* plan = nullptr;
        std::vector<RunParts> runs;
        Run look;
    };
    FieldSpec readSpec(const FieldPlan& plan);
    void startField(const FieldPlan& plan, const Run& look);
    void finishField();
    void readSimpleField(const XmlElement& element, std::size_t depth);
    // Whether the child of the run belongs to a field and was read as such.
    bool readFieldPart(const XmlElement& run, const XmlElement& child, const RunLook& own);
    void keepCode(const XmlElement& run, const XmlElement& child);
    void addMarker(OpaqueXml xml, MarkerRole role, const FieldPlan& plan, const Run& look);
    Block readFieldBlock(const std::vector<XmlElement>& elements, const FieldPlan& plan, Place place,
                         const XmlElement& owner);
    Position here() const; // in the paragraph: at a Field, if this is in its result
    bool isInField() const;

    // story_revisions.cpp
    ChangeMark readChangeMark(const XmlElement& element, bool isParagraphEnd);
    void readChanged(const XmlElement& element, std::size_t depth); // what w:ins and its like are around
    // The marks that two children of the element are. Null if it has neither, or is none.
    Ref<RevisionMarks> readMarks(const XmlElement& owner, std::string_view inserted,
                                 std::string_view deleted);
    Ref<RevisionMarks> readParagraphEnd(const XmlElement& paragraph); // after its content

    PartReading& part_;
    DocxReading& document_;
    StoryKind kind_;
    RangeMarkers markers_;
    BlockId paragraph_; // the one that is read, or was read last
    BlockId firstParagraph_;
    InlineBuilder content_;
    Ref<RunProps> numberLook_;
    MoveRanges moves_;
    std::optional<ChangeMark> inserted_, deleted_; // around what is read now
    Ref<Link> link_;
    FieldPlans plans_;
    std::vector<ActiveField> fields_;  // the innermost last
    std::unique_ptr<KeptCode> code_;   // null outside of one
    const FieldPlan* loose_ = nullptr; // whose code is read now, each piece of which is kept on its own
    bool isInCode_ = false;            // in an instruction that the model has as text
    std::unordered_map<const FieldPlan*, PairId> pairs_;
    std::uint32_t lastSize_ = 0; // of the paragraph read last
};

// The header or footer that the relationship leads to, read when it is first asked for. Nothing if there is
// none or it is damaged, which is reported once.
std::optional<StoryId> readHeader(PartReading& main, std::string_view relationship, StoryKind kind);

} // namespace de
