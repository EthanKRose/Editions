#pragma once

#include "core/model/nodes.h"
#include "io/docx/docx_reading.h"
#include "io/docx/inline_builder.h"
#include "io/docx/range_markers.h"
#include "io/docx/revision_reader.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <vector>

namespace de {

// Internal to the .docx importer: the blocks of one story and all that is in them, with the repairs of
// SPEC 8.3. Recursive, but never deeper than DocumentLimits::blockNesting for blocks, and the same again for
// wrappers in a paragraph.
class StoryReader {
public:
    StoryReader(PartReading& part, StoryKind kind) : part_(part), document_(part.document), kind_(kind) {}

    // Of an element such as w:body or w:hdr, without the w:sectPr at the end of a body. Once.
    BlockList read(const XmlElement& story);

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
    void readBreak(const XmlElement& element, const Run& look);
    void addOpaque(const XmlElement& element, const Run& look);
    Run lookOf(const RunLook& own) const; // of a run here: with the changes and the link that it is in
    Position here() const { return {paragraph_, content_.size()}; }

    // story_revisions.cpp
    static bool isChange(const XmlElement& element); // w:ins and its like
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
    InlineBuilder content_;
    MoveRanges moves_;
    std::optional<ChangeMark> inserted_, deleted_; // around what is read now
    Ref<Link> link_;
    std::uint32_t lastSize_ = 0; // of the paragraph read last
};

// The header or footer that the relationship leads to, read when it is first asked for. Nothing if there is
// none or it is damaged, which is reported once.
std::optional<StoryId> readHeader(PartReading& main, std::string_view relationship, StoryKind kind);

} // namespace de
