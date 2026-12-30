#pragma once

#include "core/derived/field_values.h"
#include "core/derived/list_labels.h"
#include "layout/layout_state.h"
#include "layout/table_borders.h"
#include "layout/table_widths.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace de {

// A cell with its content, before the height of its row is known. Lengths are from the left edge of the
// region that the table is in.
struct RowCell {
    Place place;
    Emu x = 0, width = 0;
    Emu contentX = 0, contentWidth = 0, marginTop = 0, marginBottom = 0;
    Ref<Content> content; // from its own top left corner
    Emu contentHeight = 0;
    // For content of this width, from the least up to the most, `content` differs only by that. None if there
    // are borders, shading or tables in it, or if ParagraphLayout does not know.
    Emu leastWidth = 1, mostWidth = 0;
    bool isMergedUp = false, isMergedDown = false;
    VerticalAlignment alignment = VerticalAlignment::Top;
    Shading shading;
    std::uint32_t lines = 0; // of the content
    bool isDone = true;      // all that is left of the text is in `content`
    BreakState next;         // where it goes on, or its end
};

// A row, or the part of one that is on a page.
struct RowLayout {
    std::vector<RowCell> cells;
    std::vector<TableLine> top, bottom, down;
    Emu roomAbove = 0, roomBelow = 0; // of the lines above, which are in the row, and below, which are not
    Emu height = 0;                   // that it asks for if merged cells count as if they were not
    Emu least = 0;                    // that the document asks for
    bool isExact = false, isWhole = false; // and nothing else; not to be split
    bool isDone = true;
    std::uint32_t lines = 0; // how many are in it
};

// What is known of one version of a row. Later parts are empty until someone needs them.
struct RowEntry {
    Ref<Row> row;
    // What the look depends on, besides the row.
    Ref<TableProps> table;
    Ref<StyleSheet> styles;
    std::uint32_t index = 0, rows = 0;
    Ref<RowLook> look;
    // What the text depends on too.
    Ref<Numbering> numbering;
    Emu defaultTabStop = 0;
    std::vector<ListLabel> labels;
    std::vector<std::pair<std::optional<FieldValue>, std::optional<Emu>>> values; // with extra widths
    Ref<RowNeeds> needs;
    // And the layout.
    Ref<Row> above, below;
    bool isBelowHeader = false; // `above` is one that repeats
    Ref<std::vector<Emu>> columns;
    std::uint32_t notesBefore = 0;
    NumberFormat noteFormat = NumberFormat::Decimal;
    bool hasNotes = false;
    Ref<RowLayout> layout;
};

// Remembered rows, for any threads, as LineStore remembers lines. It holds two generations: when the newer
// one is full, the older one goes, and what was used since then has moved to the newer one.
class RowStore {
public:
    static constexpr std::size_t defaultCells = 20'000; // in each generation; one takes about 1 KB

    explicit RowStore(std::size_t maxCells = defaultCells) : maxCells_(maxCells) {}

    Ref<RowEntry> find(const Row& row); // null if there is none
    void put(Ref<RowEntry> entry);

private:
    using Entries = std::unordered_map<const Row*, Ref<RowEntry>>;
    void insert(Ref<RowEntry> entry, Entries& gone); // with the mutex held

    std::mutex mutex_; // of the next three
    Entries newer_, older_;
    std::size_t cells_ = 0; // in newer_
    const std::size_t maxCells_;
};

} // namespace de
