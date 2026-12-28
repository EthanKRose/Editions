#pragma once

#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "io/base/limits.h"
#include "io/rtf/rtf_definitions.h"
#include "io/rtf/rtf_state.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Internal to the RTF reader: makes paragraphs and tables of the text, and keeps to the limits. What goes
// over one throws RtfStopped.
class RtfBlocks {
public:
    RtfBlocks(RtfDefinitions& definitions, const Limits& limits, RtfBudget& budget)
        : definitions_(definitions), limits_(limits), budget_(budget) {}

    std::size_t addLink(Link link); // its number from 1
    // Content of the next paragraph. `link` is such a number, or 0.
    void add(std::u16string_view text, const RtfLook& look, std::size_t link);
    void add(InlineObject object, const RtfLook& look, std::size_t link);
    // The number or bullet as text, which counts only if the paragraph is in no list.
    void setLabel(std::u16string text, const RtfLook& look);
    bool hasContent() const { return !text_.empty(); }
    // Whether there was anything to see: more than blanks and ends of paragraphs and cells.
    bool hasAnything() const { return hasAnything_; }

    // `mark` is the look of its end.
    void endParagraph(const RtfParagraph& said, const RtfLook& mark, NumId oldList, bool isInTable);
    void endCell(const RtfParagraph& said, const RtfLook& mark, NumId oldList);
    void endRow(const RtfRowFormat& format);
    void endTable(const RtfRowFormat& format); // if there is one, with a row that has not ended

    // What was made. Whoever takes it for a document ends it with a paragraph.
    std::vector<Block> takeBlocks() { return std::move(blocks_); }
    BlockId newId();

private:
    struct RawRun {
        std::uint32_t end = 0, look = 0;
        std::size_t link = 0;
    };
    struct RawCell {
        RtfCellFormat format;
        int start = 0;
        std::vector<Block> blocks;
    };
    struct RawRow {
        RtfRowLook format;
        std::vector<RawCell> cells;
    };
    void addRun(const RtfLook& look, std::size_t link);
    void countInline();
    void putLabelIn();
    TableProps tableProps(const RtfRowLook& format) const;
    CellProps cellProps(const RtfCellFormat& format, const RtfRowLook& row, const TableProps& table) const;
    Ref<Row> rowOf(RawRow& raw, const std::vector<int>& edges, const TableProps& table);

    RtfDefinitions& definitions_;
    const Limits& limits_;
    RtfBudget& budget_;
    std::vector<Block> blocks_;
    std::uint64_t ids_ = 0;
    std::size_t inlines_ = 0;
    std::vector<Ref<Link>> links_;
    std::map<RtfLook, std::uint32_t> lookNumbers_;
    std::vector<const RtfLook*> looks_;

    std::u16string text_;
    std::vector<RawRun> runs_;
    std::vector<InlineObject> objects_;
    std::vector<std::size_t> objectPlaces_;
    bool hasAnything_ = false;
    std::u16string label_;
    RtfLook labelLook_;

    std::vector<RawRow> rows_;
    std::vector<std::vector<Block>> cells_;
    std::vector<Block> cell_;
    std::size_t tableBytes_ = 0;             // that are given back at its end
    std::vector<Ref<CellProps>> cellsAbove_; // of the last row that was made
};

} // namespace de
