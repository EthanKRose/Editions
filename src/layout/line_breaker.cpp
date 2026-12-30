#include "layout/line_breaker.h"

#include "core/derived/number_text.h"
#include "layout/run_font.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace de {

namespace {

using ItemKind = InlineItem::Kind;

// What a line is made of: a cluster of text, or an item.
struct Atom {
    std::uint32_t begin = 0;
    Emu advance = 0;
    LineBreak breakAfter = LineBreak::None;
    bool isSpace = false;
    const InlineItem* item = nullptr;
    std::uint32_t segment = noSegment; // of text, or that an item shows; an index in segments_
    bool isInLetter = false; // a later part of a letter that is several capitals, or of a page number

    static constexpr std::uint32_t noSegment = 0xFFFFFFFF;
    bool endsLine() const { return breakAfter == LineBreak::Mandatory; }
};

// Text between two items, or that an item shows. Shaped alone (SPEC 7.2).
struct Segment {
    std::uint32_t begin = 0; // in the display text
    Ref<ShapedText> shaped;
    std::uint32_t length = 0;  // of the shaped text
    std::u16string shown = {}; // that text, if an item shows it
};

// Of a list item. Not inside Breaker, which has an optional one: Clang could not tell there that a member
// with default values can be constructed.
struct Label {
    LinePart part;
    LinePart tab; // the one behind it; shown if it has a leader
    FontMetrics metrics;
    Emu shift = 0;
};

bool endsPage(const InlineItem& item) {
    return item.kind == ItemKind::PageBreak || item.kind == ItemKind::ColumnBreak;
}
bool isAnchor(const InlineItem& item) {
    return item.kind == ItemKind::Image && isFloat(std::get<Ref<Image>>(item.object));
}
bool endsLine(const InlineItem& item) { return item.kind == ItemKind::LineBreak || endsPage(item); }

// Spaces that may reach over the end of a line.
bool isSpace(char16_t c) {
    return c == u' ' || c == u'\u1680' || (c >= u'\u2000' && c <= u'\u200A' && c != u'\u2007') ||
           c == u'\u205F' || c == u'\u3000';
}

// Lengths along a line, from the edge where the paragraph starts. A tab ends one section and begins the
// next, whose text moves while it grows if the stop is not one for its start.
class Ruler {
public:
    Ruler(Emu start, Emu limit) : from_(start), stop_(start), limit_(limit) {}

    void addText(Emu advance, bool isSpace, bool isPeriod) {
        if (isPeriod && !std::exchange(hasPeriod_, true))
            beforePeriod_ = width_;
        width_ += advance;
        if (!isSpace)
            visible_ = width_;
    }
    // To this stop, which is behind end().
    void addTab(Emu position, TabKind kind) {
        from_ = end();
        stop_ = position;
        kind_ = kind;
        width_ = visible_ = 0;
        hasPeriod_ = false;
    }

    Emu sectionStart() const {
        switch (kind_) {
        case TabKind::Center:
            return std::max(from_, stop_ - visible_ / 2);
        case TabKind::End:
            return std::max(from_, stop_ - visible_);
        case TabKind::Decimal:
            return std::max(from_, stop_ - (hasPeriod_ ? beforePeriod_ : visible_));
        default:
            return stop_;
        }
    }
    Emu end() const { return sectionStart() + width_; }
    Emu visibleEnd() const { return sectionStart() + visible_; }
    bool isTooLong() const { return visibleEnd() > limit_; }
    Emu limit() const { return limit_; }

private:
    Emu from_, stop_, limit_; // the end of the last section, and where this one is to be
    TabKind kind_ = TabKind::Start;
    Emu width_ = 0, visible_ = 0; // with and without spaces at the end
    Emu beforePeriod_ = 0;        // the width up to the first period, if there is one
    bool hasPeriod_ = false;
};

// What indents leave for text: half an inch, or a quarter of a narrow region.
Emu leastRoom(Emu width) { return std::min(fromPoints(36), width / 4); }
Emu limitOf(const ParagraphProps& props, Emu width) {
    return width - std::min(limited(props.indentEnd.value_or(0), -maxLength), width - leastRoom(width));
}

class Breaker {
public:
    Breaker(const ParagraphInput& input, TextShaper& shaper, Emu width, std::uint32_t from)
        : input_(input), content_(input.content), props_(input.props), shaper_(shaper),
          width_(limited(width)), from_(from), at_(from), isRight_(input.props.rightToLeft.value_or(false)) {
        for (const TabStop& stop : props_.tabs.value_or(std::vector<TabStop>()))
            if (stop.kind != TabKind::Bar && stop.kind != TabKind::Clear)
                stops_.push_back(stop);
        hasCapitals_ = std::ranges::any_of(content_.looks, [](const SpanLook& look) {
            return look.props->caps.value_or(false) || look.props->smallCaps.value_or(false);
        });
        addAtoms();
        isSameInOthers_ =
            !isRight_ && !input.label && props_.alignment.value_or(Alignment::Start) == Alignment::Start &&
            props_.indentStart.value_or(0) == 0 && props_.indentEnd.value_or(0) == 0 &&
            props_.indentFirstLine.value_or(0) == 0 &&
            std::ranges::none_of(content_.items,
                                 [](const InlineItem& item) { return item.kind == ItemKind::Tab; });
    }

    ParagraphLayout run() {
        ParagraphLayout result;
        std::size_t first = 0;
        bool needsLine = true;
        while (needsLine) {
            const Emu start = startOf(first);
            std::size_t last = lineEnd(first, start);
            Line line = buildUpTo(first, last, start);
            needsLine = !endsParagraph(last, line);
            at_ = line.end;
            result.lines.push_back(std::make_shared<const Line>(std::move(line)));
            first = last;
        }
        if (isSameInOthers_) {
            result.leastWidth = leastWidth_;
            result.mostWidth = mostWidth_;
        }
        return result;
    }

    ParagraphLayout runAround(const LineRoom& room) {
        constexpr int mostBelow = 3;
        ParagraphLayout result;
        std::size_t first = 0;
        Emu y = room.top;
        int below = 0;
        for (bool needsLine = true; needsLine && below < mostBelow;) {
            auto [line, last] = lineAround(first, y, room);
            needsLine = !endsParagraph(last, line);
            y += line.above + line.height;
            below += y > room.limit ? 1 : 0;
            at_ = line.end;
            result.lines.push_back(std::make_shared<const Line>(std::move(line)));
            first = last;
        }
        return result;
    }

    ContentWidths widths() {
        ContentWidths result;
        const Emu indent = startOf(1); // of all lines but the first
        for (std::size_t first = 0; first < atoms_.size() || first == 0;) {
            const Emu start = startOf(first);
            result.least = std::max(result.least, start);
            Ruler ruler(start, limit());
            Emu word = start;
            Emu visible = word;
            for (; first < atoms_.size(); ++first) {
                const Atom& atom = atoms_[first];
                add(ruler, atom);
                word += atom.advance;
                if (!atom.isSpace)
                    visible = word;
                result.least = std::max(result.least, visible);
                if (atom.breakAfter != LineBreak::None)
                    word = visible = indent;
                if (atom.endsLine())
                    break;
            }
            result.most = std::max(result.most, ruler.visibleEnd());
            ++first;
        }
        for (const Atom& atom : atoms_)
            if (atom.item && isAnchor(*atom.item))
                if (const Image& image = *std::get<Ref<Image>>(atom.item->object); takesRoom(image))
                    result.least = std::max(result.least, limited(image.width));
        result.most = std::max(result.most, result.least);
        const Emu end = width_ - limit();
        result.least = std::max<Emu>(result.least + end, 0);
        result.most = std::max(result.most + end, result.least);
        return result;
    }

private:
    // A soft hyphen or a cut ligature can be wider than it was measured. More steps than this are not worth
    // the time: what then reaches over the end is no wider than a hyphen.
    static constexpr int maxStepsBack = 8;

    Direction direction() const { return isRight_ ? Direction::RightToLeft : Direction::LeftToRight; }
    std::uint32_t textSize() const { return static_cast<std::uint32_t>(content_.text.size()); }
    std::uint32_t endOf(std::size_t atom) const {
        return atom + 1 < atoms_.size() ? atoms_[atom + 1].begin : textSize();
    }

    // ---- Measuring ----

    void addAtoms() {
        std::uint32_t note = input_.notesBefore;
        std::uint32_t begin = 0;
        for (const InlineItem& item : content_.items) {
            addText(begin, item.offset);
            note += item.isNumberedNote() ? 1 : 0;
            if (item.offset >= from_)
                addItem(item, note);
            begin = item.offset + 1;
        }
        addText(begin, textSize());
    }

    void addText(std::uint32_t begin, std::uint32_t end) {
        if (begin == end || end <= from_)
            return;
        const std::u16string_view text = std::u16string_view(content_.text).substr(begin, end - begin);
        while (span_ < content_.spans.size() && content_.spans[span_].end <= begin)
            ++span_;
        std::vector<StyledSpan> spans;
        for (std::size_t i = span_; i < content_.spans.size() && content_.spans[i].begin < end; ++i) {
            spans.push_back(content_.spans[i]);
            spans.back().begin = std::max(spans.back().begin, begin) - begin;
            spans.back().end = std::min(spans.back().end, end) - begin;
        }
        const Ref<ShapedText> shaped = shaper_.shape(text, spans, direction());
        const auto clusters = shaper_.clusters(*shaped);
        for (std::size_t i = 0; i < clusters.size(); ++i) {
            const Cluster& cluster = clusters[i];
            if (begin + cluster.begin < from_)
                continue;
            const std::size_t next = i + 1 < clusters.size() ? clusters[i + 1].begin : text.size();
            const bool isBlank = next == cluster.begin + 1 && isSpace(text[cluster.begin]);
            const std::uint32_t at = begin + cluster.begin;
            const bool isJoined = isInWholeField(begin + static_cast<std::uint32_t>(next));
            atoms_.push_back({at, cluster.advance, isJoined ? LineBreak::None : cluster.breakAfter, isBlank,
                              nullptr, static_cast<std::uint32_t>(segments_.size()),
                              isInWholeField(at) || (hasCapitals_ && isInLetter(at))});
        }
        segments_.push_back({begin, shaped, end - begin});
    }

    // Whether a field goes on here that is as one letter.
    bool isInWholeField(std::uint32_t offset) const {
        const auto field = std::ranges::upper_bound(content_.fields, offset, {}, &InlineField::end);
        return field != content_.fields.end() && field->begin < offset && field->extraWidth;
    }

    // Whether a letter goes on here that is several capitals. A field is one unit of the model too, but can
    // be long.
    bool isInLetter(std::uint32_t offset) const {
        if (content_.map.toDisplay(content_.map.toModel(offset)) == offset)
            return false;
        const auto field = std::ranges::upper_bound(content_.fields, offset, {}, &InlineField::end);
        return field == content_.fields.end() || offset <= field->begin;
    }

    // `note` is its number if it is one.
    void addItem(const InlineItem& item, std::uint32_t note) {
        if (isAnchor(item)) { // stands with the text behind it, and breaks no word
            if (!atoms_.empty() && !atoms_.back().item && !atoms_.back().endsLine())
                atoms_.back().breakAfter = atoms_.back().isSpace ? LineBreak::Allowed : LineBreak::None;
            atoms_.push_back({item.offset, 0, LineBreak::None, true, &item});
            return;
        }
        // Text is joined to a note mark behind it, and may leave any other item but a break.
        if (!atoms_.empty() && !endsLine(item) && atoms_.back().breakAfter != LineBreak::Mandatory)
            atoms_.back().breakAfter = item.kind == ItemKind::Note ? LineBreak::None : LineBreak::Allowed;
        Atom atom{item.offset, 0, LineBreak::Allowed, false, &item};
        if (endsLine(item)) {
            atom.breakAfter = LineBreak::Mandatory;
        } else if (item.kind == ItemKind::Image) {
            atom.advance = limited(std::get<Ref<Image>>(item.object)->width);
        } else if (item.kind == ItemKind::Note) {
            atom.breakAfter = LineBreak::None;
            if (item.isNumberedNote())
                atom.advance = addShown(atom, numberOf(note));
        } else if (item.kind == ItemKind::Opaque) {
            const OpaqueXml& xml = *std::get<Ref<OpaqueInline>>(item.object)->xml;
            const std::u16string& shown = xml.label.empty() ? xml.plainText : xml.label;
            // A box without text is as wide as the font is high.
            atom.advance = shown.empty() ? limited(spanAt(item.offset).font.size) : addShown(atom, shown);
        }
        atoms_.push_back(atom);
    }

    std::u16string numberOf(std::uint32_t note) const {
        const std::u16string result = numberText(note, input_.noteFormat);
        return result.empty() ? numberText(note, NumberFormat::Decimal) : result;
    }

    // The width of text that an item shows.
    Emu addShown(Atom& atom, const std::u16string& text) {
        StyledSpan span = spanAt(atom.begin);
        span.begin = 0;
        span.end = static_cast<std::uint32_t>(text.size());
        atom.segment = static_cast<std::uint32_t>(segments_.size());
        segments_.push_back({atom.begin, shaper_.shape(text, {&span, 1}, direction()), span.end, text});
        return std::max<Emu>(shaper_.line(*segments_.back().shaped, 0, span.end).width, 0);
    }

    const StyledSpan& spanAt(std::uint32_t offset) {
        while (content_.spans[span_].end <= offset)
            ++span_;
        return content_.spans[span_];
    }

    // ---- Breaking ----

    // Where the text of the line begins, behind the label.
    Emu startOf(std::size_t firstAtom) {
        label_.reset();
        hangingStop_.reset();
        const Emu moved = slot_ ? slot_->left - edge() : 0;
        const Emu indent = std::min(ownIndent() + moved, lastStart());
        if (firstAtom > 0 || from_ > 0)
            return indent;
        const Emu hanging = ownHanging();
        const Emu start = std::min(indent + hanging, lastStart());
        if (hanging < 0)
            hangingStop_ = indent;
        return input_.label ? addLabel(start) : start;
    }

    Emu addLabel(Emu start) {
        const ListLabel& label = *input_.label;
        const bool isSpaced = label.suffix == LabelSuffix::Space;
        const std::u16string text = label.text + (isSpaced ? u" " : u"");
        const LabelText shown = labelText(text, *input_.labelLook);
        const auto length = static_cast<std::uint32_t>(shown.text.size());
        const Ref<ShapedText> shaped = shaper_.shape(shown.text, shown.spans, direction());
        const Emu space = isSpaced ? shaper_.clusters(*shaped).back().advance : 0;
        label_.emplace();
        label_->part.kind = LinePart::Kind::Label;
        label_->part.glyphs = shaper_.line(*shaped, 0, length);
        label_->part.width = label_->part.glyphs.width;
        label_->metrics = shaper_.metrics(shown.font);
        label_->shift = baselineShift(*input_.labelLook, shown.font.size);
        for (GlyphSpan& each : label_->part.glyphs.visual)
            for (Point& position : each.positions)
                position.y -= label_->shift;
        label_->part.shown = text;
        const Emu width = label_->part.width - space;
        const Emu before = label.alignment == Alignment::Center ? width / 2
                           : label.alignment == Alignment::End  ? width
                                                                : 0;
        label_->part.x = start - before;
        const Emu end = start - before + label_->part.width;
        if (label.suffix != LabelSuffix::Tab)
            return end;
        const TabStop stop = nextStop(end);
        const Emu position = stop.position > limit() ? std::max(end, lastStart()) : stop.position;
        label_->tab.kind = LinePart::Kind::Label;
        label_->tab.leader = stop.leader;
        label_->tab.x = end;
        label_->tab.width = position - end;
        return position;
    }

    // The first stop behind this place.
    TabStop nextStop(Emu x) const {
        TabStop result;
        const auto found = std::ranges::upper_bound(stops_, x, {}, &TabStop::position);
        const bool isHanging = hangingStop_ && *hangingStop_ > x;
        if (isHanging && (found == stops_.end() || *hangingStop_ <= found->position)) {
            result.position = *hangingStop_;
        } else if (found != stops_.end()) {
            result = *found;
        } else {
            const Emu asked = limited(input_.defaultTabStop);
            const Emu step = asked > 0 ? asked : fromTwips(720);
            result.position = x >= 0 ? (x / step + 1) * step : -((-x - 1) / step) * step;
        }
        return result;
    }

    Emu limit() const { return slot_ ? slot_->right : limitOf(props_, width_); }
    Emu lastStart() const {
        return limit() -
               leastRoom(slot_ && slot_->isCut ? std::min(width_, slot_->right - slot_->left) : width_);
    }
    Emu ownIndent() const { return limited(props_.indentStart.value_or(0), -maxLength); }
    Emu ownHanging() const { return limited(props_.indentFirstLine.value_or(0), -maxLength); }
    // Where the line that stands out most begins.
    Emu edge() const {
        const Emu last = limitOf(props_, width_) - leastRoom(width_);
        return std::min(ownIndent(), last) + std::min<Emu>(ownHanging(), 0);
    }

    // Adds the atom to the line, and says whether it is a tab to a stop behind the end of the line, which
    // goes to the next line if it is not the first on this one.
    bool add(Ruler& ruler, const Atom& atom) const {
        if (!atom.item || atom.item->kind != ItemKind::Tab) {
            ruler.addText(atom.advance, atom.isSpace, !atom.item && content_.text[atom.begin] == u'.');
            return false;
        }
        const Emu from = ruler.end();
        TabStop stop = nextStop(from);
        const bool isBehind = stop.position > ruler.limit();
        if (isBehind)
            stop.position = std::max(from, ruler.limit());
        ruler.addTab(stop.position, stop.kind);
        return isBehind && stop.kind == TabKind::Start;
    }

    // Behind the last atom of the line that begins with `first`, or `first` if its first word has no room
    // beside a float. Notes in which other regions it ends there.
    std::size_t lineEnd(std::size_t first, Emu start) {
        Ruler ruler(start, limit());
        std::size_t lead = first; // the first one with a width
        while (lead < atoms_.size() && atoms_[lead].item && isAnchor(*atoms_[lead].item))
            ++lead;
        std::size_t lastBreak = lead;
        const bool isBeside = slot_ && slot_->isCut;
        for (std::size_t i = first; i < atoms_.size(); ++i) {
            const Atom& atom = atoms_[i];
            const bool isLeft = add(ruler, atom);
            const bool needsRoom = !atom.isSpace && !atom.endsLine();
            const bool isFull = isLeft || (needsRoom && ruler.isTooLong());
            if (isBeside && isFull && lastBreak <= lead)
                return first;
            if (i > lead && isFull)
                if (const std::size_t end = lastBreak > lead ? lastBreak : letterOf(i); end > lead) {
                    mostWidth_ =
                        std::min(mostWidth_, (end == lastBreak ? wordEnd(ruler, i) : ruler.visibleEnd()) - 1);
                    return end;
                }
            if (i > lead && needsRoom)
                leastWidth_ = std::max(leastWidth_, ruler.visibleEnd());
            if (atom.endsLine())
                return i + 1;
            if (atom.breakAfter == LineBreak::Allowed)
                lastBreak = i + 1;
        }
        return atoms_.size();
    }

    // Where the word would end on this line that goes to the next one. Of a very long word only the start
    // counts: many lines can break in one.
    Emu wordEnd(Ruler ruler, std::size_t atom) const {
        constexpr std::size_t most = 32;
        Emu result = ruler.visibleEnd();
        for (std::size_t i = atom + 1; i < std::min(atom + most, atoms_.size()) &&
                                       atoms_[i - 1].breakAfter == LineBreak::None && !atoms_[i].endsLine();
             ++i) {
            add(ruler, atoms_[i]);
            result = std::max(result, ruler.visibleEnd());
        }
        return result;
    }

    // The first atom of the letter that this one is of.
    std::size_t letterOf(std::size_t atom) const {
        while (atoms_[atom].isInLetter)
            --atom;
        return atom;
    }

    // The next possible end before `last`, or else the end of the letter before, if there is one.
    std::size_t stepBack(std::size_t first, std::size_t last) const {
        for (std::size_t i = last - 1; i > first; --i)
            if (atoms_[i - 1].breakAfter != LineBreak::None)
                return i;
        const std::size_t end = letterOf(last - 1);
        return end > first ? end : last;
    }

    // ---- Building ----

    // Whether no line follows the one that ends behind these atoms.
    bool endsParagraph(std::size_t last, const Line& line) const {
        return last == atoms_.size() &&
               (line.begin == line.end || !atoms_[last - 1].endsLine() || line.endsPage);
    }

    // The line of these atoms, or of fewer if it gets too long by where it ends. That is then in `last`.
    Line buildUpTo(std::size_t first, std::size_t& last, Emu start) {
        Line result = build(first, last, start);
        for (int step = 0; step < maxStepsBack && isBrokenTooLong_; ++step) {
            last = stepBack(first, last);
            result = build(first, last, start);
        }
        return result;
    }

    // ---- Beside floats ----

    struct Around {
        Line line;
        std::size_t last = 0; // behind its last atom
    };

    // The line that begins with this atom, at `y` or below the floats there.
    Around lineAround(std::size_t first, Emu y, const LineRoom& room) {
        constexpr int mostTrials = 4; // SPEC 7.6: three more if it gets higher
        const Emu left = isRight_ ? width_ - limitOf(props_, width_) : edge();
        const Emu right = isRight_ ? width_ - edge() : limitOf(props_, width_);
        const std::uint32_t begin = at_;
        Emu top = y;
        while (top <= room.limit) {
            Emu height = 1;
            std::vector<LineRoom::Slot> slots = room.slotsAt(top, height, left, right);
            for (int trial = 0; trial < mostTrials && !slots.empty(); ++trial) {
                at_ = begin;
                std::optional<Around> made = lineIn(slots, first);
                if (!made)
                    break;
                height = std::max(height, made->line.height);
                std::vector<LineRoom::Slot> now = room.slotsAt(top, height, left, right);
                if (now == slots) {
                    made->line.above = top - y;
                    return std::move(*made);
                }
                slots = std::move(now);
            }
            const std::optional<Emu> below = room.below(top, height, left, right);
            if (!below)
                break;
            top = *below;
        }
        at_ = begin;
        // Below the end of the region.
        Around last = lineIn({{left, right, false}}, first).value_or(Around());
        last.line.above = top - y;
        return last;
    }

    // The line in these parts, from left to right. None if no word fits in any of them.
    std::optional<Around> lineIn(std::vector<LineRoom::Slot> slots, std::size_t first) {
        if (isRight_) {
            std::ranges::reverse(slots);
            for (LineRoom::Slot& each : slots)
                each = {width_ - each.right, width_ - each.left, each.isCut};
        }
        std::optional<Around> result;
        std::optional<Label> label;
        const std::size_t firstSpan = lineSpan_;
        for (const LineRoom::Slot& slot : slots) {
            slot_ = slot;
            const std::size_t from = result ? result->last : first;
            Emu start = startOf(from);
            if (result)
                start = slot.left; // only the first part has an indent
            std::size_t last = lineEnd(from, start);
            if (last == from && from < atoms_.size())
                continue;
            Line part = buildUpTo(from, last, start);
            at_ = part.end;
            if (!result) {
                label = label_;
                result = Around{std::move(part), last};
            } else {
                Line& line = result->line;
                line.end = part.end;
                line.endsPage = part.endsPage;
                line.endsColumn = part.endsColumn;
                line.parts.insert(isRight_ ? line.parts.begin() : line.parts.end(),
                                  std::make_move_iterator(part.parts.begin()),
                                  std::make_move_iterator(part.parts.end()));
                result->last = last;
            }
            if (last == atoms_.size() || atoms_[last - 1].endsLine())
                break;
        }
        slot_.reset();
        if (result) {
            label_ = std::move(label);
            lineSpan_ = firstSpan;
            setHeight(result->line, endsParagraph(result->last, result->line));
        }
        return result;
    }

    // The line of these atoms. Sets isBrokenTooLong_.
    Line build(std::size_t first, std::size_t last, Emu start) {
        Line line;
        line.begin = at_;
        line.end = last > first ? endOf(last - 1) : at_;
        line.endsPage = last > first && atoms_[last - 1].item && endsPage(*atoms_[last - 1].item);
        line.endsColumn = line.endsPage && atoms_[last - 1].item->kind == ItemKind::ColumnBreak;
        if (label_) {
            line.parts.push_back(label_->part);
            if (label_->tab.leader != TabLeader::None)
                line.parts.push_back(label_->tab);
        }
        Ruler ruler(start, limit());
        std::size_t section = line.parts.size(); // its first part
        Emu used = 0;                            // of the section, by its parts
        Emu tooWide = 0;                         // of the parts, over what was measured
        const auto endSection = [&] {
            for (std::size_t i = section; i < line.parts.size(); ++i)
                line.parts[i].x += ruler.sectionStart();
            section = line.parts.size();
            used = 0;
        };
        for (std::size_t i = first; i < last;) {
            const Atom& atom = atoms_[i];
            LinePart part;
            part.begin = atom.begin;
            if (!atom.item) {
                Emu measured = 0;
                for (; i < last && !atoms_[i].item && atoms_[i].segment == atom.segment; ++i) {
                    add(ruler, atoms_[i]);
                    measured += atoms_[i].advance;
                }
                part.end = endOf(i - 1);
                part.glyphs = textOf(atom.segment, part.begin, part.end);
                part.width = part.glyphs.width;
                tooWide += part.width - measured;
            } else {
                ++i;
                part.end = part.begin + 1;
                part.width = atom.advance;
                if (atom.item->kind == ItemKind::Tab) {
                    const Emu from = ruler.end();
                    endSection();
                    add(ruler, atom);
                    part.kind = LinePart::Kind::Tab;
                    part.leader = nextStop(from).leader;
                    part.x = from; // its width is known when the text behind it is
                    line.parts.push_back(std::move(part));
                    section = line.parts.size();
                    continue;
                }
                add(ruler, atom);
                if (endsLine(*atom.item))
                    continue;
                part.kind = isAnchor(*atom.item) ? LinePart::Kind::Anchor : LinePart::Kind::Object;
                if (part.kind == LinePart::Kind::Anchor) {
                    // has no height either
                } else if (atom.item->kind == ItemKind::Image)
                    part.height = limited(std::get<Ref<Image>>(atom.item->object)->height);
                else if (atom.segment != Atom::noSegment) {
                    part.glyphs = shownOf(atom);
                    part.shown = segments_[atom.segment].shown;
                }
            }
            part.x = used;
            used += part.width;
            line.parts.push_back(std::move(part));
        }
        endSection();
        for (std::size_t i = 0; i < line.parts.size(); ++i)
            if (line.parts[i].kind == LinePart::Kind::Tab)
                line.parts[i].width =
                    (i + 1 < line.parts.size() ? line.parts[i + 1].x : ruler.sectionStart()) -
                    line.parts[i].x;

        const bool isBroken = last < atoms_.size() && atoms_[last - 1].breakAfter == LineBreak::Allowed;
        isBrokenTooLong_ =
            isBroken && last > first + 1 && tooWide > 0 && ruler.visibleEnd() + tooWide > ruler.limit();
        isSameInOthers_ = isSameInOthers_ && tooWide <= 0;
        setHeight(line, endsParagraph(last, line));
        line.start = start;
        align(line, first, last, ruler.limit() - ruler.visibleEnd() - tooWide);
        return line;
    }

    // Raises the glyphs of a part and gives them the offsets of the display text. Those that an item shows
    // all get its offset.
    void place(LineGlyphs& glyphs, std::uint32_t begin, bool isShown) {
        std::size_t& span = glyphSpan_;
        if (isShown)
            glyphs.clusters.clear(); // they are none of the paragraph
        for (PlacedCluster& each : glyphs.clusters)
            each.begin += begin;
        for (GlyphSpan& each : glyphs.visual)
            for (std::size_t i = 0; i < each.glyphs.size(); ++i) {
                each.clusters[i] = isShown ? begin : begin + each.clusters[i];
                while (span > 0 && content_.spans[span].begin > each.clusters[i])
                    --span;
                while (content_.spans[span].end <= each.clusters[i])
                    ++span;
                each.positions[i].y -= shiftOf(span);
            }
    }

    // How far a span is raised.
    Emu shiftOf(std::size_t span) const {
        const SpanLook& look = content_.looks[span];
        return baselineShift(*look.props, fullSize(content_.spans[span].font.size, look.isSmall));
    }

    LineGlyphs textOf(std::uint32_t index, std::uint32_t begin, std::uint32_t end) {
        const Segment& segment = segments_[index];
        LineGlyphs result = shaper_.line(*segment.shaped, begin - segment.begin, end - segment.begin);
        place(result, segment.begin, false);
        return result;
    }
    LineGlyphs shownOf(const Atom& atom) {
        const Segment& segment = segments_[atom.segment];
        LineGlyphs result = shaper_.line(*segment.shaped, 0, segment.length);
        place(result, segment.begin, true);
        return result;
    }

    void setHeight(Line& line, bool isLast) {
        Emu ascent = 0, descent = 0, leading = 0;
        const auto count = [&](const FontMetrics& metrics, Emu shift) {
            ascent = std::max(ascent, metrics.ascent + shift);
            descent = std::max(descent, metrics.descent - shift);
            leading = std::max(leading, metrics.leading);
        };
        while (lineSpan_ < content_.spans.size() && content_.spans[lineSpan_].end <= line.begin)
            ++lineSpan_;
        for (std::size_t i = lineSpan_; i < content_.spans.size() && content_.spans[i].begin < line.end; ++i)
            count(metricsOf(i), shiftOf(i));
        for (const LinePart& part : line.parts) {
            ascent = std::max({ascent, part.glyphs.ascent, part.height});
            descent = std::max(descent, part.glyphs.descent);
        }
        if (label_)
            count(label_->metrics, label_->shift);
        if (isLast) {
            const FontRequest font = spanFor(input_.mark, FontSlot::Ascii).font;
            count(shaper_.metrics(font), 0);
        }

        const Emu natural = ascent + descent + leading;
        const LineSpacing spacing = props_.lineSpacing.value_or(LineSpacing());
        line.height = natural;
        line.baseline = ascent;
        if (spacing.rule == LineSpacingRule::Multiple && spacing.value > 0) {
            constexpr Emu whole = 240;
            line.height = natural * std::min<Emu>(spacing.value, 132 * whole) / whole; // as far as Word goes
            line.baseline += std::min<Emu>(line.height - natural, 0);
        } else if (spacing.rule == LineSpacingRule::Exactly && spacing.value > 0) {
            line.height = limited(spacing.value);
            line.baseline = line.height - descent;
        } else if (spacing.rule == LineSpacingRule::AtLeast && limited(spacing.value) > natural) {
            line.height = limited(spacing.value);
            line.baseline += line.height - natural;
        }
    }

    // Of a span. Neighbouring spans often differ in their look only, and most lines have the same one.
    const FontMetrics& metricsOf(std::size_t span) {
        const FontRequest& font = content_.spans[span].font;
        if (!knownFont_ || *knownFont_ != font) {
            knownFont_ = font;
            knownMetrics_ = shaper_.metrics(font);
        }
        return knownMetrics_;
    }

    // Moves the parts to their places in the region, from left to right. `room` is what the line leaves.
    void align(Line& line, std::size_t first, std::size_t last, Emu room) {
        const Alignment alignment = props_.alignment.value_or(Alignment::Start);
        const bool isLast = endsParagraph(last, line) || line.endsPage;
        Emu shift = 0;
        if (alignment == Alignment::Center || alignment == Alignment::End)
            shift = std::max<Emu>(alignment == Alignment::End ? room : room / 2, 0);
        else if (alignment == Alignment::Distribute || (alignment == Alignment::Justify && !isLast))
            justify(line, first, last, room);
        line.start += shift;
        if (isRight_)
            line.start = width_ - line.start;
        for (LinePart& part : line.parts) {
            part.x += shift;
            if (isRight_)
                part.x = width_ - part.x - part.width;
        }
        if (isRight_)
            std::ranges::reverse(line.parts);
    }

    // Shares `room` among the spaces behind the last tab, but for those at the end of the line.
    void justify(Line& line, std::size_t first, std::size_t last, Emu room) const {
        std::size_t end = last;
        while (end > first && (atoms_[end - 1].isSpace || atoms_[end - 1].endsLine()))
            --end;
        std::size_t begin = end;
        Emu count = 0;
        for (; begin > first && !(atoms_[begin - 1].item && atoms_[begin - 1].item->kind == ItemKind::Tab);
             --begin)
            count += isWidened(atoms_[begin - 1]) ? 1 : 0;
        if (room <= 0 || count == 0)
            return;
        const std::uint32_t from = atoms_[begin].begin, to = endOf(end - 1);
        Emu moved = 0, done = 0;
        for (LinePart& part : line.parts) {
            if (part.kind == LinePart::Kind::Label || part.begin < from)
                continue;
            part.x += moved;
            if (part.kind != LinePart::Kind::Text)
                continue;
            Emu inside = 0; // how far what comes next in this part has moved
            std::size_t span = 0, glyph = 0;
            for (PlacedCluster& cluster : part.glyphs.clusters) {
                cluster.x += inside;
                std::vector<GlyphSpan>& spans = part.glyphs.visual;
                while (span < spans.size() &&
                       (glyph == spans[span].glyphs.size() || spans[span].clusters[glyph] == cluster.begin)) {
                    if (glyph == spans[span].glyphs.size()) {
                        ++span;
                        glyph = 0;
                    } else {
                        spans[span].positions[glyph++].x += inside;
                    }
                }
                const auto atom = std::ranges::lower_bound(atoms_, cluster.begin, {}, &Atom::begin);
                if (cluster.begin >= to || !isWidened(*atom))
                    continue;
                ++done; // the units that do not divide go one by one to the last spaces
                const Emu more = room * done / count - room * (done - 1) / count;
                inside += more;
                if (span < spans.size())
                    spans[span].advance += more; // a space has a glyph, the last one there
            }
            part.glyphs.width += inside;
            part.width += inside;
            moved += inside;
        }
    }
    bool isWidened(const Atom& atom) const { return atom.isSpace && content_.text[atom.begin] == u' '; }

    const ParagraphInput& input_;
    const InlineContent& content_;
    const ParagraphProps& props_;
    TextShaper& shaper_;
    const Emu width_;
    const std::uint32_t from_;
    std::uint32_t at_; // where the next line begins
    const bool isRight_;

    bool hasCapitals_ = false;
    std::vector<TabStop> stops_; // by position
    std::vector<Atom> atoms_;    // from from_ on
    std::vector<Segment> segments_;
    std::size_t span_ = 0, lineSpan_ = 0; // that of the text being measured, and that at at_
    std::size_t glyphSpan_ = 0;           // that of the last glyph that was placed

    std::optional<LineRoom::Slot> slot_; // of the part beside floats being made, from the start of the line
    std::optional<Label> label_;         // of the line being made
    std::optional<Emu> hangingStop_;     // of the first line
    bool isBrokenTooLong_ = false;       // the line could end where it does, but got wider by that
    bool isSameInOthers_ = false;        // see ParagraphLayout::leastWidth
    Emu leastWidth_ = 0, mostWidth_ = maxLength;
    std::optional<FontRequest> knownFont_;
    FontMetrics knownMetrics_;
};

} // namespace

ParagraphLayout breakLines(const ParagraphInput& input, TextShaper& shaper, Emu width,
                           std::uint32_t fromOffset) {
    return Breaker(input, shaper, width, fromOffset).run();
}

ParagraphLayout breakLinesAround(const ParagraphInput& input, TextShaper& shaper, Emu width,
                                 std::uint32_t fromOffset, const LineRoom& room) {
    return Breaker(input, shaper, width, fromOffset).runAround(room);
}

ContentWidths contentWidths(const ParagraphInput& input, TextShaper& shaper) {
    return Breaker(input, shaper, maxLength, 0).widths();
}

TextEdges textEdges(const ParagraphProps& props, Emu width) {
    width = limited(width);
    const Emu end = limitOf(props, width), last = end - leastRoom(width);
    const Emu indent = std::min(limited(props.indentStart.value_or(0), -maxLength), last);
    return {indent + std::min<Emu>(limited(props.indentFirstLine.value_or(0), -maxLength), 0), end};
}

Emu shownEnd(const Line& line, const InlineContent& content, Emu width, bool isRightToLeft) {
    std::uint32_t spaces = line.end; // where they begin
    const auto isHanging = [&](std::uint32_t offset) {
        const char16_t c = content.text[offset];
        const auto isThere = [offset](const LinePart& part) {
            return part.kind == LinePart::Kind::Anchor && part.begin == offset;
        };
        return isSpace(c) || (c == objectCharacter && std::ranges::any_of(line.parts, isThere)) ||
               c == u'\n' || c == u'\u2028' || c == u'\u2029';
    };
    if (line.endsPage)
        --spaces;
    while (spaces > line.begin && isHanging(spaces - 1))
        --spaces;
    Emu result = isRightToLeft ? 0 : width;
    const auto show = [&](Emu left, Emu right) {
        result = isRightToLeft ? std::min(result, left) : std::max(result, right);
    };
    for (const LinePart& part : line.parts) {
        if (part.kind == LinePart::Kind::Anchor)
            continue;
        if (part.kind != LinePart::Kind::Text) {
            show(part.x, part.x + part.width);
            continue;
        }
        const std::vector<PlacedCluster>& clusters = part.glyphs.clusters;
        for (std::size_t i = 0; i < clusters.size(); ++i)
            if (clusters[i].begin < spaces)
                show(part.x + clusters[i].x,
                     part.x + (i + 1 < clusters.size() ? clusters[i + 1].x : part.width));
    }
    return result;
}

Emu spaceBetween(const ParagraphProps* above, const ParagraphProps& below) {
    constexpr Emu automatic = fromPoints(14);
    const bool isSameStyle = above && above->style == below.style;
    const auto isLeftOut = [isSameStyle](const ParagraphProps& props) {
        return isSameStyle && props.contextualSpacing.value_or(false);
    };
    const bool isAfterAuto = above && above->spaceAfterAuto.value_or(false);
    const bool isBeforeAuto = below.spaceBeforeAuto.value_or(false);
    Emu result = 0;
    if (above && !isLeftOut(*above))
        result += isAfterAuto ? automatic : limited(above->spaceAfter.value_or(0));
    if (!isLeftOut(below) && !(isBeforeAuto && isAfterAuto && result > 0))
        result += isBeforeAuto ? automatic : limited(below.spaceBefore.value_or(0));
    return result;
}

} // namespace de
