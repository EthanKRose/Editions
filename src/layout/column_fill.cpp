#include "layout/column_fill.h"

#include "layout/line_breaker.h"
#include "layout/paragraph_stack.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace de {

using Cause = ColumnEnd::Cause;

ColumnFill::ColumnFill(BodyText& text, PageFloats& floats, ColumnStart start, const ColumnRoom& room)
    : text_(&text), floats_(&floats), start_(std::move(start)), room_(room), section_(0) {
    if (!start_.ended)
        start_.at = text.forColumn(start_.at, room_.width);
    at_ = start_.at;
    if (!start_.ended && at_.leaf < text.leaves().size()) {
        section_ = text.sectionOf(at_.leaf);
        header_ = text.headerFor(at_, room_.most);
    }
    notes_ = NoteArea(text.notes(), room_.width, start_.notes);
    seeFloats();
}

void ColumnFill::seeFloats() {
    exclusions_ = floats_->seenFrom(room_.corner);
    endOfFloats_ = 0;
    isBesideFloats_ = false;
    for (const Exclusion& each : exclusions_) {
        const Rect& rect = each.rect;
        if (rect.x >= room_.width || rect.x + rect.width <= 0 || rect.y >= room_.most)
            continue;
        endOfFloats_ = std::max(endOfFloats_, rect.y + rect.height);
        isBesideFloats_ = true;
    }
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
    const Emu border =
        at_.linesBefore() > 0 ? 0 : roomOf(text_->propsOf(at_.leaf)->borderTop.value_or(Border()));
    const Spot first = text_->around(at_, roomFrom(border));
    const Line& line = *text_->flowOf(first).layout->lines[first.line];
    return border + line.above + line.height;
}

Emu ColumnFill::topOf(const Flow& flow, bool isInBox) const {
    if (at_.linesBefore() > 0)
        return y_;
    if (!pieces_.empty())
        return y_ + below_ + gapBetween(*text_->propsOf(pieces_.back().first.leaf), *flow.props, isInBox);
    const Emu top = isInBox ? 0 : roomOf(flow.props->borderTop.value_or(Border()));
    if (!start_.isAfterBreak)
        return top;
    const Emu space = spaceBetween(nullptr, *flow.props);
    return top + (room_.isOnTop
                      ? std::clamp<Emu>(textRoom() - flow.layout->lines.front()->height - top, 0, space)
                      : space);
}

// ---- Floats ----

bool ColumnFill::findFloats(const Spot& at, Emu top) {
    const Flow& flow = text_->flowOf(at);
    if (room_.isTrial || !takesFloats_ || !flow.content || flow.content->items.empty() || floats_->isFull())
        return false;
    const BlockId block = text_->leaves()[at.leaf].id();
    const FloatFrame frame = floats_->frame({room_.corner.x, 0, room_.width, 0}, room_.corner.y + top);
    Emu y = top;
    for (std::size_t i = at.line; i < flow.layout->lines.size(); ++i) {
        const Line& line = *flow.layout->lines[i];
        y += line.above + line.height;
        if (y > textRoom() && !(room_.isOnTop && pieces_.empty() && i == at.line && line.above == 0))
            return false;
        bool isAny = false;
        forFloats(*flow.content, line.begin, line.end, [&](const InlineItem& item) {
            if (!takesRoom(*std::get<Ref<Image>>(item.object)) || floats_->has({block, item.offset}) ||
                floats_->isFull() || !takesFloats_)
                return;
            if (!isAny && !wouldKeep({at.leaf, i, {}, at.from, at.before})) {
                takesFloats_ = false;
                return;
            }
            floats_->add(floatAt(*flow.content, item, block, frame), at.leaf);
            isAny = true;
        });
        if (isAny) {
            text_->see(at.leaf);
            seeFloats();
            return true;
        }
        if (!takesFloats_)
            return false;
    }
    return false;
}

bool ColumnFill::wouldKeep(const Spot& line) const {
    const bool hadText = text_->hasText;
    ColumnFill ahead = *this;
    ahead.takesFloats_ = false;
    bool isSettled = false; // it can end behind the leaf
    while (!isSettled && ahead.step())
        isSettled = ahead.at_.leaf > line.leaf && !ahead.pieces_.empty() && ahead.mayBreakBefore(ahead.at_);
    text_->hasText = hadText;
    const Spot& next = ahead.end_.next.at;
    return isSettled || next.leaf > line.leaf ||
           (next.leaf == line.leaf && next.linesBefore() > line.linesBefore());
}

bool ColumnFill::isCoveredBy(const Exclusion& part) const {
    LineRoom room;
    room.exclusions = {part};
    room.exclusions.front().rect.x -= room_.corner.x;
    room.exclusions.front().rect.y -= room_.corner.y;
    const auto isTouched = [&](Emu y, Emu height) {
        return room.below(y, height, 0, room_.width).has_value();
    };
    if (!notes_.isEmpty() && isTouched(room_.most - notes_.height(), notes_.height()))
        return true;
    if (header_ && !pieces_.empty() && isTouched(headerTop_, header_->height))
        return true;
    return std::ranges::any_of(pieces_, [&](const Piece& piece) {
        if (piece.rows)
            return isTouched(piece.y, piece.rows->height);
        Emu y = piece.y;
        const std::vector<Ref<Line>>& lines = text_->flowOf(piece.first).layout->lines;
        for (std::size_t i = piece.first.line; i < piece.first.line + piece.lines; ++i) {
            y += lines[i]->above;
            if (isTouched(y, lines[i]->height))
                return true;
            y += lines[i]->height;
        }
        return false;
    });
}

bool ColumnFill::step() {
    if (hasEnded_)
        return false;
    if (start_.ended) {
        finish(at_, *start_.ended);
        return false;
    }
    const bool isEmpty = pieces_.empty(), isNew = at_.linesBefore() == 0;
    const auto isBreakBefore = [&] {
        return isNew && !(isEmpty && room_.isFirst) &&
               text_->propsOf(at_.leaf)->pageBreakBefore.value_or(false);
    };
    // Before the notes that are left take their room, those of the first line.
    if (!hasBegun_ && at_.leaf < text_->leaves().size() && !text_->rowOf(at_.leaf) && !isBreakBefore()) {
        const Emu top = topOf(text_->flowOf(at_), start_.isInBox);
        if (findFloats(text_->around(at_, roomFrom(top)), top))
            return true;
    }
    if (!std::exchange(hasBegun_, true))
        begin();
    if (hasEnded_)
        return false;
    if (at_.leaf == text_->leaves().size()) {
        finish(at_, Cause::Document);
        return false;
    }
    if (isNew && text_->sectionOf(at_.leaf) != section_) {
        finish(at_, Cause::Section);
        return false;
    }
    if (const LeafRow* row = text_->rowOf(at_.leaf)) {
        placeRow(*row);
        return !hasEnded_;
    }
    const std::size_t above = isEmpty ? 0 : pieces_.back().first.leaf;
    if (isBreakBefore()) {
        finish(at_, Cause::PageBreak);
        return false;
    }
    at_ = text_->forColumn(at_, room_.width);
    const bool isInBox = isEmpty ? start_.isInBox : isNew && text_->isJoined(above, at_.leaf, room_.width);
    const Emu top = topOf(text_->flowOf(at_), isInBox);
    const Spot first = text_->around(at_, roomFrom(top));
    if (findFloats(first, top))
        return true;
    const Flow& flow = text_->flowOf(first);
    text_->hasText = text_->hasText || flow.content;
    const std::vector<Ref<Line>>& lines = flow.layout->lines;
    y_ = top;
    below_ = 0;

    Piece piece{first, y_, 0};
    Spot here = first;
    for (; here.line < lines.size(); ++here.line) {
        const Line& line = *lines[here.line];
        const bool hasLine = !isEmpty || piece.lines > 0;
        if (hasLine && mayBreakBefore(here))
            lastBreak_ = LastBreak{here, notes_.mark()};
        // Where the box ends, there must be room for its border.
        const Border below = flow.props->borderBottom.value_or(Border());
        const bool isEnd = below.style != BorderStyle::None && here.line + 1 == lines.size() &&
                           !text_->isJoined(at_.leaf, text_->shownFrom(at_.leaf + 1), room_.width);
        const bool isForced = !hasLine && room_.isOnTop && line.above == 0;
        const Emu end = y_ + line.above + line.height + (isEnd ? roomOf(below) : 0);
        if ((!isForced && end > textRoom()) ||
            !notes_.add(text_->notesOn(flow, line), noteRoom(end), isForced)) {
            if (piece.lines > 0)
                pieces_.push_back(piece);
            finishFull(here);
            return false;
        }
        y_ += line.above + line.height;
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
    Emu top = isEmpty ? 0 : y_;
    if (!isEmpty && !isBelowRow)
        top += below_ +
               gapBetween(*text_->propsOf(pieces_.back().first.leaf), *emptyOf<ParagraphProps>(), false);
    if (!isEmpty && mayBreakBefore(at_))
        lastBreak_ = LastBreak{at_, notes_.mark()};
    const NoteArea::Mark before = notes_.mark();
    const auto place = [&](bool isMoved) { // from `top` on
        const bool canForce = room_.isOnTop && !isMoved, hasHeader = isEmpty && header_;
        y_ = top + (hasHeader ? header_->height : 0);
        std::optional<PlacedRows> result =
            placeWithNotes(table, row, notes, isEmpty && !hasHeader && canForce, isBelowRow && !isMoved);
        if (hasHeader &&
            (!result || (result->next && result->rows == 0))) { // the row needs the room of the header
            notes_.goBack(before);
            result.reset();
            if (canForce) {
                header_.reset();
                table.header.reset();
                y_ = top;
                result = placeWithNotes(table, row, notes, true, isBelowRow);
            }
        }
        return result;
    };
    std::optional<PlacedRows> placed = place(false);
    // Below floats that it touches, as rows are never narrower.
    const auto [left, right] = std::ranges::minmax(*table.columns);
    while (placed) {
        const std::optional<Emu> below =
            roomFrom(top).below(top, y_ + placed->height + placed->below - top, left, right);
        if (!below)
            break;
        notes_.goBack(before);
        top = headerTop_ = *below;
        placed = place(true);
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
    if (whole->rows + (whole->next ? 1U : 0U) > 1) {
        if (std::optional<PlacedRows> part = place(0, true))
            whole = std::move(part);
    }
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
        finish(room_.isOnTop && !pieces_.empty() ? place : start_.at, Cause::Full);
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
    // Beside floats, a place has other lines, so only counted from the start of the paragraph they compare.
    std::erase_if(pieces_, [&next](const Piece& piece) {
        return piece.first.leaf > next.leaf ||
               (piece.first.leaf == next.leaf && piece.first.linesBefore() >= next.linesBefore() &&
                !next.inside);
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
        last.lines = std::min(last.lines, next.linesBefore() - last.first.linesBefore());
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
        result +=
            flow.layout->lines[last.first.line + i]->above + flow.layout->lines[last.first.line + i]->height;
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
        boxesOf(stack, room_.width, start_.isInBox || start_.at.linesBefore() > 0,
                !pieces_.empty() && pieces_.back().first.leaf == next);
    const std::size_t firstItem = page.items.size(), firstCell = page.cells.size(),
                      firstFloat = page.floats.size();
    if (header_ && !pieces_.empty())
        append(page, header_->content, {corner.x, corner.y + headerTop_});
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        const Piece& piece = pieces_[i];
        const Point at{corner.x, corner.y + piece.y};
        if (piece.rows)
            append(page, piece.rows->content, at);
        else {
            const BlockId block = text_->leaves()[piece.first.leaf].id();
            page.items.push_back({at, fragmentOf(block, stack[i], boxes[i]), piece.first.width});
            const Fragment& fragment = *page.items.back().fragment;
            if (!fragment.content || fragment.content->items.empty())
                continue;
            forFloats(*fragment.content, fragment.lines.front().line->begin, fragment.lines.back().line->end,
                      [&](const InlineItem& item) {
                          if (!floats_->has({block, item.offset}))
                              page.floats.push_back(
                                  floatAt(*fragment.content, item, block,
                                          floats_->frame({corner.x, 0, room_.width, 0}, at.y)));
                      });
        }
    }
    for (std::size_t i = firstItem; i < page.items.size(); ++i)
        page.items[i].inColumn = column;
    for (std::size_t i = firstCell; i < page.cells.size(); ++i)
        page.cells[i].inColumn = column;
    for (std::size_t i = firstFloat; i < page.floats.size(); ++i)
        page.floats[i].inColumn = column;
}

} // namespace de
