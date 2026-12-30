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
    start_.at = text.forColumn(start_.at, room_.width);
    at_ = start_.at;
    if (at_.leaf < text.leaves().size()) {
        section_ = text.sectionOf(at_.leaf);
        header_ = text.headerFor(at_, room_.most);
    }
}

bool ColumnFill::step() {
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
            y_ +=
                room_.isOnTop ? std::clamp<Emu>(room_.height - lines.front()->height - y_, 0, space) : space;
        }
    }
    below_ = 0;

    Piece piece{at_, y_, 0};
    Spot here = at_;
    for (; here.line < lines.size(); ++here.line) {
        const Line& line = *lines[here.line];
        const bool hasLine = !isEmpty || piece.lines > 0;
        if (hasLine && mayBreakBefore(here))
            lastBreak_ = here;
        // Where the box ends, there must be room for its border.
        const Border below = flow.props->borderBottom.value_or(Border());
        const bool isEnd = below.style != BorderStyle::None && here.line + 1 == lines.size() &&
                           !text_->isJoined(at_.leaf, text_->shownFrom(at_.leaf + 1), room_.width);
        if ((hasLine || !room_.isOnTop) && y_ + line.height + (isEnd ? roomOf(below) : 0) > room_.height) {
            if (piece.lines > 0)
                pieces_.push_back(piece);
            finish(lastBreakOr(here), Cause::Full);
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
    const std::size_t count = table.table->rows.size();
    if (row == 0 && !at_.inside)
        text_->beginTable(next.table, notes);
    // The next row has a say in the border between them, so also in whether this one fits; and all of them if
    // they are merged.
    TableFlow& tables = text_->tables();
    std::size_t last = row + 1;
    while (!tables.isMergedUp(*table.table, row) &&
           tables.isMergedUp(*table.table, static_cast<std::uint32_t>(last)))
        ++last;
    text_->see(leaves.rows[index - row + std::min(last, count - 1)].first);

    const bool isBelowRow = !isEmpty && row > 0;
    if (isEmpty)
        y_ = header_ ? header_->height : 0;
    else if (!isBelowRow)
        y_ += below_ +
              gapBetween(*text_->propsOf(pieces_.back().first.leaf), *emptyOf<ParagraphProps>(), false);
    if (!isEmpty && mayBreakBefore(at_))
        lastBreak_ = at_;
    const auto place = [&](bool mustPlace) {
        return tables.place(table, row, at_.leaf, notes, at_.inside.get(), room_.height - y_, mustPlace,
                            isBelowRow);
    };
    std::optional<PlacedRows> placed = place(isEmpty && !header_ && room_.isOnTop);
    if (isEmpty && header_ && (!placed || placed->next)) { // the row needs the room of the header
        if (room_.isOnTop) {
            header_.reset();
            table.header.reset();
            y_ = 0;
            placed = place(true);
        } else {
            placed.reset();
        }
    }
    if (!placed) {
        finish(lastBreakOr(at_), Cause::Full);
        return;
    }
    const Emu y = std::exchange(y_, y_ + placed->height);
    const std::size_t lines = placed->lines, behind = index + placed->rows;
    below_ = placed->below;
    const std::optional<BreakState> rest = std::exchange(placed->next, {});
    pieces_.push_back({at_, y, lines, std::move(placed)});
    if (rest)
        finish({at_.leaf, at_.line + lines, std::make_shared<const BreakState>(*rest)}, Cause::Full);
    else
        at_ = {text_->shownFrom(leaves.rows[behind - 1].end)};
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

Spot ColumnFill::lastBreakOr(const Spot& place) const {
    return lastBreak_ ? *lastBreak_ : room_.isOnTop ? place : start_.at;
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
               (piece.first.leaf == next.leaf && piece.first.line >= next.line);
    });
    hasEnded_ = true;
    end_.cause = cause;
    end_.next = {next, cause != Cause::Full, false};
    if (pieces_.empty()) {
        if (cause == Cause::Full)
            end_.next = start_;
        return;
    }
    Piece& last = pieces_.back();
    if (last.first.leaf == next.leaf)
        last.lines = std::min(last.lines, next.line - last.first.line);
    end_.next.isInBox = next.linesBefore() == 0 && text_->isJoined(last.first.leaf, next.leaf, room_.width);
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
