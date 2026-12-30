#include "layout/body_text.h"

#include "layout/paragraph_stack.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace de {

const std::vector<ColumnSpan>& BodyText::columnsOf(std::size_t section) {
    std::vector<ColumnSpan>& result = columns_[section];
    if (result.empty())
        result = de::columnsOf(*state_.leaves->sections[section]);
    return result;
}

bool BodyText::isHidden(std::size_t leaf) {
    return !leaves()[leaf].place.table && cache_.isHidden(state_.document, state_.derived, leaves()[leaf]);
}

std::size_t BodyText::shownFrom(std::size_t leaf) {
    const std::size_t count = leaves().size();
    const bool isAny = leaf < count;
    while (leaf < count && isHidden(leaf))
        ++leaf;
    see(leaf);
    return leaf == count && isAny && !hasText ? count - 1 : leaf;
}

// ---- Lines ----

std::uint32_t BodyText::Counted::countTo(std::uint32_t offset) {
    if (content)
        for (; next < content->items.size() && content->items[next].offset < offset; ++next)
            notes += content->items[next].isNumberedNote() ? 1U : 0U;
    return notesBefore + notes;
}

void BodyText::enterSectionOf(std::size_t leaf) {
    const std::size_t section = sectionOf(leaf);
    for (std::size_t each = section_ ? *section_ + 1 : 0; each <= section; ++each) {
        // shortcut: numbers that begin anew on each page go on; they need the pages before the lines.
        const NoteNumbering numbering =
            noteNumbering(*state_.document.settings, *state_.leaves->sections[each]);
        if (each == 0 || numbering.restart == NoteRestart::EachSection)
            notes_ = numbering.start.value_or(1) - 1;
    }
    section_ = std::max(section, section_.value_or(0));
}

BodyText::Counted& BodyText::countedOf(std::size_t leaf) {
    const auto found = counted_.find(leaf);
    if (found != counted_.end())
        return found->second;
    enterSectionOf(leaf);
    Counted counted;
    counted.notesBefore = notes_;
    if (const LeafRow* row = state_.leaves->rowOf(leaf)) {
        notes_ += tables_.notesIn(row->first, row->end);
    } else if (leaves()[leaf].paragraph) {
        counted.content = cache_.content(state_.document, state_.derived, leaves()[leaf]);
        notes_ += tables_.notesIn(leaf, leaf + 1);
    }
    return counted_.emplace(leaf, std::move(counted)).first->second;
}

Ref<ParagraphProps> BodyText::propsOf(std::size_t leaf) {
    return state_.leaves->rowOf(leaf) ? emptyOf<ParagraphProps>()
                                      : cache_.props(state_.document, leaves()[leaf]);
}

const Flow& BodyText::flowOf(const Spot& place) {
    if (place.around)
        return *place.around;
    Counted& counted = countedOf(place.leaf);
    for (const Lines& each : counted.lines)
        if (each.from == place.from && each.width == place.width)
            return each.flow;
    counted.lines.push_back({place.from, place.width,
                             cache_.get(state_.document, state_.derived, leaves()[place.leaf], place.width,
                                        counted.notesBefore, place.from)});
    return counted.lines.back().flow;
}

bool BodyText::isRebroken(std::size_t leaf) {
    const Leaf& found = leaves()[leaf];
    return found.paragraph && !found.place.table && haveOtherWidths(columnsOf(found.section)) &&
           cache_.content(state_.document, state_.derived, found)->text.size() <= mostRebroken;
}

Spot BodyText::forColumn(Spot place, Emu width) {
    if (place.leaf == leaves().size() || state_.leaves->rowOf(place.leaf))
        return place;
    const std::vector<ColumnSpan>& columns = columnsOf(sectionOf(place.leaf));
    if (haveOtherWidths(columns) && leaves()[place.leaf].paragraph && !isRebroken(place.leaf))
        width = narrowest(columns);
    if (place.linesBefore() > 0 && (place.width != width || place.around)) {
        const std::uint32_t offset =
            place.line > 0 ? flowOf(place).layout->lines[place.line]->begin : place.from;
        const auto before = static_cast<std::uint32_t>(place.linesBefore());
        place = {place.leaf, 0, {}, offset, before, width};
        Spot known{place.leaf, 0, {}, 0, 0, width};
        const auto find = [&](const Spot& lines) {
            const std::vector<Ref<Line>>& all = flowOf(lines).layout->lines;
            const auto found = std::ranges::lower_bound(all, offset, {}, &Line::begin);
            if (found == all.end() || (*found)->begin != offset)
                return false;
            place.line = static_cast<std::size_t>(found - all.begin());
            place.from = lines.from;
            place.before = before - static_cast<std::uint32_t>(place.line);
            return true;
        };
        if (!isRebroken(place.leaf) && find(known))
            return place;
        for (const Lines& each : countedOf(place.leaf).lines) {
            known.from = each.from;
            if (each.width == width && each.from <= offset && find(known))
                return place;
        }
        return place;
    }
    place.width = width;
    place.around = nullptr;
    return place;
}

Spot BodyText::around(const Spot& place, const LineRoom& room) {
    constexpr Emu far = 4 * maxLength; // also lines that reach out of the column
    const std::vector<Ref<Line>>& lines = flowOf(place).layout->lines;
    Emu y = room.top;
    bool isBeside = false;
    for (std::size_t i = place.line; i < lines.size() && y <= room.limit && !isBeside; ++i) {
        isBeside = room.below(y, lines[i]->height, -far, far).has_value();
        y += lines[i]->height;
    }
    if (!isBeside)
        return place;
    Spot result{place.leaf, 0, {}, place.from, static_cast<std::uint32_t>(place.linesBefore()), place.width};
    if (place.line > 0)
        result.from = lines[place.line]->begin;
    result.around = std::make_shared<const Flow>(
        cache_.around(state_.document, state_.derived, leaves()[place.leaf], place.width,
                      countedOf(place.leaf).notesBefore, result.from, room));
    return result;
}

bool BodyText::isJoined(std::size_t above, std::size_t below, Emu width) {
    if (below >= leaves().size())
        return false;
    const Leaf &a = leaves()[above], &b = leaves()[below];
    return a.section == b.section && a.place == b.place &&
           isOneBox(*cache_.props(state_.document, a), *cache_.props(state_.document, b), width);
}

// ---- Tables ----

const TableAt& BodyText::tableAt(std::size_t index) {
    if (!table_ || tableIndex_ != index) {
        Ref<std::vector<Emu>>& columns = state_.columns[index];
        if (!columns)
            columns = tables_.columnsOf(index);
        table_ = tables_.at(**state_.leaves->tables[index].table, columns);
        tableIndex_ = index;
    }
    return *table_;
}

std::optional<PlacedRows> BodyText::headerFor(const Spot& place, Emu height) {
    const LeafRow* first = place.leaf < leaves().size() ? state_.leaves->rowOf(place.leaf) : nullptr;
    if (!first)
        return {};
    const std::size_t firstRow = state_.leaves->tables[first->table].firstRow;
    const auto row = static_cast<std::uint32_t>(first - &state_.leaves->rows[firstRow]);
    const Table& table = **state_.leaves->tables[first->table].table;
    const std::uint32_t count = tables_.headersOf(table, row);
    if (count == 0 || count >= row + 1)
        return {};
    PlacedRows result;
    TableAt header = tableAt(first->table);
    header.end = count;
    std::uint32_t notes = notesBeforeTables_[first->table];
    while (result.rows < count) {
        const std::size_t leaf = state_.leaves->rows[firstRow + result.rows].first;
        const std::optional<PlacedRows> placed =
            tables_.place(header, static_cast<std::uint32_t>(result.rows), leaf, notes, nullptr,
                          height / 2 - result.height, false, result.rows > 0);
        if (!placed || placed->next)
            return {};
        append(result.content, placed->content, {0, result.height});
        result.height += placed->height;
        result.rows += placed->rows;
        notes += tables_.notesIn(leaf, state_.leaves->rows[firstRow + result.rows - 1].end);
    }
    std::erase_if(result.content.lines, [&result](const TableLine& line) { // the row below has them
        return line.isAcross && line.rect.y == result.height;
    });
    for (PlacedFragment& item : result.content.items)
        item.isRepeated = true;
    for (CellBox& cell : result.content.cells)
        cell.isRepeated = true;
    for (PlacedFloat& each : result.content.floats)
        each.isRepeated = true;
    return result;
}

// ---- Pages ----

Checkpoint BodyText::endPage(const Spot& place, bool isAfterBreak) {
    counted_.erase(counted_.begin(), counted_.lower_bound(place.leaf));
    Checkpoint result;
    result.isAfterBreak = isAfterBreak;
    if (place.leaf == leaves().size()) {
        result.notesBefore = notes_;
        return result;
    }
    const Leaf& leaf = leaves()[place.leaf];
    result.block = leaf.id();
    result.section = state_.leaves->sections[leaf.section];
    const LeafRow* row = state_.leaves->rowOf(place.leaf);
    if (row && (place.inside || place.leaf > state_.leaves->tables[row->table].first))
        result.notesBeforeTable = notesBeforeTables_[row->table];
    const auto counted = counted_.find(place.leaf);
    if (counted == counted_.end()) { // not reached yet, so notes_ counts up to it
        enterSectionOf(place.leaf);
        result.notesBefore = notes_;
        return result;
    }
    result.linesBefore = static_cast<std::uint32_t>(place.linesBefore());
    result.inside = place.inside;
    if (!row)
        result.offset = place.line > 0 ? flowOf(place).layout->lines[place.line]->begin : place.from;
    result.notesBefore = counted->second.countTo(result.offset);
    return result;
}

Spot BodyText::startPage(const Checkpoint& start, std::size_t leaf, bool isNew) {
    seen_ = 0;
    if (isNew) {
        counted_.clear();
        notes_ = start.notesBefore;
        section_ = sectionOf(leaf);
        notesBeforeTables_.clear();
        if (const LeafRow* row = leaf < leaves().size() ? rowOf(leaf) : nullptr)
            notesBeforeTables_[row->table] = start.notesBeforeTable;
        if (start.offset > 0) { // the leaf counts from its own start
            Counted before;
            before.content = cache_.content(state_.document, state_.derived, leaves()[leaf]);
            notes_ -= before.countTo(start.offset);
        }
    }
    if (start.inside || leaf == leaves().size() || rowOf(leaf))
        return {leaf, start.linesBefore, start.inside};
    return {leaf, 0, {}, start.offset, start.linesBefore}; // forColumn() finds its line
}

} // namespace de
