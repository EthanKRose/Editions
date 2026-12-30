#include "layout/column_fill.h"

#include "layout/line_breaker.h"
#include "layout/paragraph_stack.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace de {

using Cause = ColumnEnd::Cause;

ColumnFill::ColumnFill(BodyText& text, ColumnStart start, const ColumnRoom& room)
    : text_(&text), start_(std::move(start)), room_(room), section_(0) {
    if (!start_.ended)
        start_.at = text.forColumn(start_.at, room_.width);
    at_ = start_.at;
    if (!start_.ended && at_.leaf < text.leaves().size()) {
        section_ = text.sectionOf(at_.leaf);
        header_ = text.headerFor(at_, room_.most);
    }
    notes_ = NoteArea(text.notes(), room_.width, start_.notes);
}

void ColumnFill::begin() {
    if (start_.notes.isEmpty() || at_.leaf == text_->leaves().size())
        return; // finish() gives notes without text all of the room
    notes_.fill(noteRoom(leastHeight()), false);
    if (notes_.isEmpty()) // the text waits, or it would pass them by on every page
        finish(at_, Cause::Full);
}

Emu ColumnFill::leastHeight() {
    if (const LeafRow* row = text_->rowOf(at_.leaf)) {
        const LeafTable& table = text_->tree().tables[row->table];
        const auto index = static_cast<std::uint32_t>(row - text_->tree().rows.data()) -
                           static_cast<std::uint32_t>(table.firstRow);
        const std::optional<PlacedRows> least =
            text_->tables().place(text_->tableAt(row->table), index, at_.leaf, text_->notesBefore(at_.leaf),
                                  at_.inside.get(), 1, true, false);
        return (header_ ? header_->height : 0) +
               (least ? least->height : 0); // there is one, as it must be placed
    }
    const Flow& flow = text_->flowOf(at_);
    const Emu line = flow.layout->lines[at_.line]->height;
    return at_.linesBefore() > 0 ? line : line + roomOf(flow.props->borderTop.value_or(Border()));
}

bool ColumnFill::step() {
    if (hasEnded_)
        return false;
    if (start_.ended) {
        finish(at_, *start_.ended);
        return false;
    }
    if (!std::exchange(hasBegun_, true))
        begin();
    if (hasEnded_)
        return false;
    if (at_.leaf == text_->leaves().size()) {
        finish(at_, Cause::Document);
        return false;
    }
    const bool isEmpty = pieces_.empty(), isNew = at_.linesBefore() == 0;
    if (isNew && text_->sectionOf(at_.leaf) != section_) {
        finish(at_, Cause::Section);
        return false;
    }
    if (const LeafRow* row = text_->rowOf(at_.leaf)) {
        placeRow(*row);
        return !hasEnded_;
    }
    const std::size_t above = isEmpty ? 0 : pieces_.back().first.leaf;
    if (isNew && !(isEmpty && room_.isFirst) && text_->propsOf(at_.leaf)->pageBreakBefore.value_or(false)) {
        finish(at_, Cause::PageBreak);
        return false;
    }
    at_ = text_->forColumn(at_, room_.width);
    const Flow& flow = text_->flowOf(at_);
    text_->hasText = text_->hasText || flow.content;
    const std::vector<Ref<Line>>& lines = flow.layout->lines;
    const bool isInBox = isEmpty ? start_.isInBox : isNew && text_->isJoined(above, at_.leaf, room_.width);
    if (isNew && !isEmpty) {
        y_ += below_ + gapBetween(*text_->propsOf(above), *flow.props, isInBox);
    } else if (isNew) {
        y_ = isInBox ? 0 : roomOf(flow.props->borderTop.value_or(Border()));
        if (start_.isAfterBreak) {
            const Emu space = spaceBetween(nullptr, *flow.props);
            y_ += room_.isOnTop ? std::clamp<Emu>(textRoom() - lines.front()->height - y_, 0, space) : space;
        }
    }
    below_ = 0;

    Piece piece{at_, y_, 0};
    Spot here = at_;
    for (; here.line < lines.size(); ++here.line) {
        const Line& line = *lines[here.line];
        const bool hasLine = !isEmpty || piece.lines > 0;
        if (hasLine && mayBreakBefore(here))
            lastBreak_ = LastBreak{here, notes_.mark()};
        // Where the box ends, there must be room for its border.
        const Border below = flow.props->borderBottom.value_or(Border());
        const bool isEnd = below.style != BorderStyle::None && here.line + 1 == lines.size() &&
                           !text_->isJoined(at_.leaf, text_->shownFrom(at_.leaf + 1), room_.width);
        const bool isForced = !hasLine && room_.isOnTop;
        const Emu end = y_ + line.height + (isEnd ? roomOf(below) : 0);
        if ((!isForced && end > textRoom()) ||
            !notes_.add(text_->notesOn(flow, line), noteRoom(end), isForced)) {
            if (piece.lines > 0)
                pieces_.push_back(piece);
            finishFull(here);
            return false;
        }
        y_ += line.height;
        ++piece.lines;
        if (line.endsPage) {
            pieces_.push_back(piece);
            ++here.line;
            finishBehindBreak(here.line < lines.size() ? here : Spot{text_->shownFrom(at_.leaf + 1)},
                              line.endsColumn);
            return false;
        }
    }
    pieces_.push_back(piece);
    at_ = {text_->shownFrom(at_.leaf + 1)};
    return true;
}

void ColumnFill::placeRow(const LeafRow& next) {
    const Leaves& leaves = text_->tree();
    const auto index = static_cast<std::size_t>(&next - leaves.rows.data());
    const auto row = static_cast<std::uint32_t>(index - leaves.tables[next.table].firstRow);
    const bool isEmpty = pieces_.empty();
    text_->hasText = true;
    TableAt table = text_->tableAt(next.table);
    if (isEmpty && header_)
        table.header = {static_cast<std::uint32_t>(header_->rows - 1), row};
    const std::uint32_t notes = text_->notesBefore(at_.leaf);
    if (row == 0 && !at_.inside)
        text_->beginTable(next.table, notes);
    const bool isBelowRow = !isEmpty && row > 0;
    if (isEmpty)
        y_ = header_ ? header_->height : 0;
    else if (!isBelowRow)
        y_ += below_ +
              gapBetween(*text_->propsOf(pieces_.back().first.leaf), *emptyOf<ParagraphProps>(), false);
    if (!isEmpty && mayBreakBefore(at_))
        lastBreak_ = LastBreak{at_, notes_.mark()};
    const NoteArea::Mark before = notes_.mark();
    std::optional<PlacedRows> placed =
        placeWithNotes(table, row, notes, isEmpty && !header_ && room_.isOnTop, isBelowRow);
    if (isEmpty && header_ &&
        (!placed || (placed->next && placed->rows == 0))) { // the row needs the room of the header
        notes_.goBack(before);
        if (room_.isOnTop) {
            header_.reset();
            table.header.reset();
            y_ = 0;
            placed = placeWithNotes(table, row, notes, true, isBelowRow);
        } else {
            placed.reset();
        }
    }
    if (!placed) {
        finishFull(at_);
        return;
    }
    const Emu y = std::exchange(y_, y_ + placed->height);
    const std::size_t lines = placed->lines, behind = index + placed->rows;
    below_ = placed->below;
    const std::optional<BreakState> rest = std::exchange(placed->next, {});
    pieces_.push_back({at_, y, lines, std::move(placed)});
    for (std::size_t i = index + 1; i < behind + (rest ? 1 : 0); ++i)
        text_->notesBefore(leaves.rows[i].first); // which counts them in order
    if (rest)
        finish({leaves.rows[behind].first, behind == index ? at_.line + lines : 0,
                std::make_shared<const BreakState>(*rest)},
               Cause::Full);
    else
        at_ = {text_->shownFrom(leaves.rows[behind - 1].end)};
}

// If the notes need more room than a part leaves them, a lower part has fewer notes, and leaves them more.
// The height of that is found by halving.
std::optional<PlacedRows> ColumnFill::placeWithNotes(const TableAt& table, std::uint32_t row,
                                                     std::uint32_t notes, bool mustPlace, bool isBelowRow) {
    constexpr int mostTrials = 8;
    const std::size_t count = table.table->rows.size();
    const LeafRow* const first = text_->rowOf(at_.leaf) - row; // of the table
    const auto place = [&](Emu room, bool isForced) {
        std::optional<PlacedRows> result =
            text_->tables().place(table, row, at_.leaf, notes, at_.inside.get(), room, isForced, isBelowRow);
        // The row behind has a say in the border between them, so also in whether the last one fits.
        const std::size_t last = row + (result ? result->rows + (result->next ? 1 : 0) : 1);
        text_->see(first[std::min(last, count - 1)].first);
        return result;
    };
    const auto hold = [&](const PlacedRows& placed, bool isForced) {
        return notes_.add(text_->notesOn(placed), noteRoom(y_ + placed.height + placed.below), isForced);
    };
    const Emu room = textRoom() - y_;
    std::optional<PlacedRows> whole = place(room, mustPlace);
    if (!whole || hold(*whole, false))
        return whole;
    if (!notes_.left().isEmpty()) // no other note can begin
        return {};
    const NoteArea::Mark before = notes_.mark();
    std::optional<PlacedRows> best;
    NoteArea bestNotes;
    Emu least = 0, most = std::min(room, whole->height + whole->below);
    for (int trial = 0; trial < mostTrials && most - least > 1; ++trial) {
        const Emu height = least + (most - least) / 2;
        std::optional<PlacedRows> placed = place(height, false);
        if (placed && hold(*placed, false)) {
            best = std::move(placed);
            bestNotes = notes_;
            notes_.goBack(before);
            least = height;
        } else {
            most = height;
        }
    }
    if (best) {
        notes_ = std::move(bestNotes);
        return best;
    }
    if (!mustPlace)
        return {};
    // Of merged rows no more than must be: the notes of the others can still wait with them.
    if (whole->rows + (whole->next ? 1U : 0U) > 1)
        whole = place(0, true);
    hold(*whole, true);
    return whole;
}

bool ColumnFill::mayBreakBefore(const Spot& place) {
    if (place.linesBefore() == 0)
        return !text_->propsOf(pieces_.back().first.leaf)->keepWithNext.value_or(false);
    const Flow& flow = text_->flowOf(place);
    constexpr std::size_t least = 2; // lines on each side
    const bool isControlled = flow.props->widowControl.value_or(false);
    return !flow.props->keepLinesTogether.value_or(false) &&
           (!isControlled ||
            (place.linesBefore() >= least && flow.layout->lines.size() - place.line >= least));
}

void ColumnFill::finishFull(const Spot& place) {
    if (lastBreak_) {
        notes_.goBack(lastBreak_->notes);
        finish(lastBreak_->at, Cause::Full);
    } else {
        finish(room_.isOnTop ? place : start_.at, Cause::Full);
    }
}

void ColumnFill::finishBehindBreak(const Spot& next, bool isColumn) {
    const bool isEnd = next.leaf == text_->leaves().size();
    const bool isOther = !isEnd && next.linesBefore() == 0 && text_->sectionOf(next.leaf) != section_;
    finish(next, !isColumn ? Cause::PageBreak
                 : isEnd   ? Cause::Document
                 : isOther ? Cause::Section
                           : Cause::ColumnBreak);
}

void ColumnFill::finish(const Spot& next, Cause cause) {
    text_->see(std::max(at_.leaf, next.leaf));
    std::erase_if(pieces_, [&next](const Piece& piece) {
        return piece.first.leaf > next.leaf ||
               (piece.first.leaf == next.leaf && piece.first.line >= next.line && !next.inside);
    });
    hasEnded_ = true;
    end_.cause = cause;
    end_.next = {next, cause != Cause::Full, false};
    if (pieces_.empty()) {
        if (cause == Cause::Full || start_.ended)
            end_.next = start_;
        notes_ = NoteArea(text_->notes(), room_.width, start_.notes);
        notes_.fill(noteRoom(0), room_.isOnTop);
        leaveNotes();
        return;
    }
    leaveNotes();
    Piece& last = pieces_.back();
    if (last.first.leaf == next.leaf)
        last.lines = std::min(last.lines, next.line - last.first.line);
    end_.next.isInBox = next.linesBefore() == 0 && text_->isJoined(last.first.leaf, next.leaf, room_.width);
}

void ColumnFill::leaveNotes() {
    end_.next.notes = notes_.left();
    const bool isEnd = end_.cause != Cause::Full && end_.cause != Cause::ColumnBreak;
    end_.next.ended = isEnd && !notes_.left().isEmpty() ? std::optional(end_.cause) : std::nullopt;
}

// ---- What is in it ----

bool ColumnFill::hasText() const {
    return std::ranges::any_of(pieces_, [this](const Piece& piece) {
        return piece.rows ||
               (text_->leaves()[piece.first.leaf].paragraph && !text_->isHidden(piece.first.leaf));
    });
}

Emu ColumnFill::height() const {
    if (pieces_.empty())
        return 0;
    const Piece& last = pieces_.back();
    if (last.rows)
        return last.y + last.rows->height + last.rows->below;
    const Flow& flow = text_->flowOf(last.first);
    Emu result = last.y;
    for (std::size_t i = 0; i < last.lines; ++i)
        result += flow.layout->lines[last.first.line + i]->height;
    const bool isOpen = hasEnded_ && (end_.next.isInBox || end_.next.at.leaf == last.first.leaf);
    return isOpen ? result : result + roomOf(flow.props->borderBottom.value_or(Border()));
}

Emu ColumnFill::heightWithSpace(std::size_t next) const {
    if (pieces_.empty())
        return 0;
    const Ref<ParagraphProps> last = text_->propsOf(pieces_.back().first.leaf), below = text_->propsOf(next);
    return height() + std::max<Emu>(spaceBetween(last.get(), *below) - spaceBetween(nullptr, *below), 0);
}

void ColumnFill::putOn(PageLayout& page, Point corner, std::uint32_t column) const {
    const std::size_t next = end_.next.at.leaf;
    std::vector<StackedLines> stack;
    stack.reserve(pieces_.size());
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        const Piece& piece = pieces_[i];
        const std::size_t below = i + 1 < pieces_.size() ? pieces_[i + 1].first.leaf : next;
        stack.push_back({piece.rows ? nullptr : &text_->flowOf(piece.first), piece.first.line, piece.lines,
                         piece.y,
                         below > piece.first.leaf && text_->isJoined(piece.first.leaf, below, room_.width)});
    }
    const std::vector<std::optional<ParagraphBox>> boxes =
        boxesOf(stack, room_.width, start_.isInBox || start_.at.before > 0,
                !pieces_.empty() && pieces_.back().first.leaf == next);
    const std::size_t firstItem = page.items.size(), firstCell = page.cells.size();
    if (header_ && !pieces_.empty())
        append(page, header_->content, corner);
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        const Piece& piece = pieces_[i];
        const Point at{corner.x, corner.y + piece.y};
        if (piece.rows)
            append(page, piece.rows->content, at);
        else
            page.items.push_back({at, fragmentOf(text_->leaves()[piece.first.leaf].id(), stack[i], boxes[i]),
                                  piece.first.width});
    }
    for (std::size_t i = firstItem; i < page.items.size(); ++i)
        page.items[i].inColumn = column;
    for (std::size_t i = firstCell; i < page.cells.size(); ++i)
        page.cells[i].inColumn = column;
}

} // namespace de
