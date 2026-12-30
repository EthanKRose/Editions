#include "layout/flow_cache.h"

#include "layout/run_font.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace de {

namespace {

// About how much memory the lines take.
std::size_t sizeOf(const ParagraphLayout& layout) {
    std::size_t result = 0;
    for (const Ref<Line>& line : layout.lines) {
        result += sizeof(Line) + sizeof(Ref<Line>) + line->parts.size() * sizeof(LinePart);
        for (const LinePart& part : line->parts) {
            result +=
                part.glyphs.clusters.size() * sizeof(PlacedCluster) + part.shown.size() * sizeof(char16_t);
            for (const GlyphSpan& span : part.glyphs.visual)
                result += sizeof(GlyphSpan) +
                          span.glyphs.size() * (sizeof(Point) + 2 * sizeof(std::uint32_t)) +
                          (span.font.family.size() + span.font.style.size()) * sizeof(char16_t);
        }
    }
    return result;
}

} // namespace

std::size_t LineStore::bytes() const {
    const std::scoped_lock lock(mutex_);
    return bytes_;
}

Ref<LineStore::Entry> LineStore::find(const Paragraph& paragraph) const {
    const std::scoped_lock lock(mutex_);
    const auto found = entries_.find(&paragraph);
    return found == entries_.end() ? nullptr : found->second;
}

void LineStore::put(Ref<Entry> entry, const Document& document) {
    if (entry->bytes > maxBytes_)
        return;
    std::unordered_map<const Paragraph*, Ref<Entry>> old; // goes when the mutex is free again
    const std::scoped_lock lock(mutex_);
    if (const auto found = entries_.find(entry->paragraph.get()); found != entries_.end()) {
        bytes_ -= found->second->bytes;
        old.insert(entries_.extract(found));
    }
    const std::size_t bytes = entry->bytes;
    offered_ += bytes;
    // Not each time, because that takes a look at the whole document.
    if (bytes_ + bytes > maxBytes_ && offered_ >= maxBytes_ / 2) {
        std::unordered_map<const Paragraph*, Ref<Entry>> kept;
        std::size_t keptBytes = 0;
        for (const Leaf& leaf : Leaves(document).all) {
            const auto found = leaf.paragraph ? entries_.find(leaf.paragraph->get()) : entries_.end();
            if (found == entries_.end())
                continue;
            keptBytes += found->second->bytes;
            kept.insert(entries_.extract(found));
        }
        old.merge(entries_);
        entries_ = std::move(kept);
        bytes_ = keptBytes;
        offered_ = 0;
    }
    if (bytes_ + bytes > maxBytes_)
        return;
    const Paragraph* key = entry->paragraph.get(); // which the entry keeps alive
    entries_.emplace(key, std::move(entry));
    bytes_ += bytes;
}

bool FlowCache::hasSameText(const Entry& a, const Entry& b) {
    return a.defaultTabStop == b.defaultTabStop && a.label == b.label &&
           isEqual(a.flow.props, b.flow.props) && isEqual(a.mark, b.mark) &&
           isEqual(a.flow.labelLook, b.flow.labelLook) && isEqual(a.flow.content, b.flow.content) &&
           ((a.notesBefore == b.notesBefore && a.noteFormat == b.noteFormat) ||
            std::ranges::none_of(a.flow.content->items, &InlineItem::isNumberedNote));
}

FlowCache::Entry FlowCache::entryOf(const Document& document, const DerivedData& derived, const Leaf& leaf,
                                    std::uint32_t notesBefore) {
    const Paragraph& paragraph = **leaf.paragraph;
    Entry entry;
    entry.paragraph = *leaf.paragraph;
    entry.flow.props = props(document, leaf);
    entry.flow.content = content(document, derived, leaf);
    entry.mark = resolver_.run(document, paragraph.props, paragraph.mark.props, leaf.place);
    if (const ListLabel* label = derived.label(paragraph.id)) {
        entry.label = *label;
        entry.flow.labelLook = resolver_.label(document, paragraph.props, paragraph.mark.props, leaf.place);
    }
    if (leaf.mark) {
        // shortcut: a list label behind the number has its look too; two labels, if a list in a note matters.
        entry.label = ListLabel{paragraph.id, {}, 0, leaf.mark->text, LabelSuffix::Nothing, Alignment::Start};
        if (const ListLabel* label = derived.label(paragraph.id)) {
            entry.label->text += u" " + label->text;
            entry.label->suffix = label->suffix;
        }
        entry.flow.labelLook = resolver_.run(document, paragraph.props, leaf.mark->look, leaf.place);
    }
    entry.defaultTabStop = document.settings->defaultTabStop;
    entry.notesBefore = notesBefore;
    entry.noteFormat = leaf.noteFormat;
    return entry;
}

ParagraphInput FlowCache::inputOf(const Entry& entry) {
    return {*entry.flow.content,
            *entry.flow.props,
            *entry.mark,
            entry.label ? &*entry.label : nullptr,
            entry.flow.labelLook.get(),
            entry.defaultTabStop,
            entry.notesBefore,
            entry.noteFormat};
}

Flow FlowCache::get(const Document& document, const DerivedData& derived, const Leaf& leaf, Emu width,
                    std::uint32_t notesBefore, std::uint32_t fromOffset) {
    if (!leaf.paragraph)
        return {props(document, leaf), nullptr,
                std::make_shared<const ParagraphLayout>(
                    ParagraphLayout{{boxFor(document, *leaf.opaque, width)}})};
    Entry entry = entryOf(document, derived, leaf, notesBefore);
    entry.width = width;
    if (fromOffset > 0) {
        entry.flow.layout = std::make_shared<const ParagraphLayout>(
            breakLines(inputOf(entry), remembering_, width, fromOffset));
        return entry.flow;
    }
    const Ref<Entry> known = lines_->find(**leaf.paragraph);
    const bool isSame = known && hasSameText(*known, entry);
    if (isSame)
        entry.content = known->content;
    if (isSame && known->flow.layout &&
        (known->width == width ||
         (known->flow.layout->leastWidth <= width && width <= known->flow.layout->mostWidth))) {
        if (known->flow.props == entry.flow.props && known->flow.content == entry.flow.content &&
            known->flow.labelLook == entry.flow.labelLook && known->mark == entry.mark)
            return known->flow;
        entry.flow.layout = known->flow.layout;
        entry.bytes = known->bytes;
    } else {
        entry.flow.layout =
            std::make_shared<const ParagraphLayout>(breakLines(inputOf(entry), shaperFor(leaf), width));
        entry.bytes = sizeOf(*entry.flow.layout) + sizeOf(**leaf.paragraph, *entry.flow.content);
    }
    Flow result = entry.flow;
    // Known lines too if they were of other objects, so that the next comparison finds the same ones.
    lines_->put(std::make_shared<const Entry>(std::move(entry)), document);
    return result;
}

Flow FlowCache::around(const Document& document, const DerivedData& derived, const Leaf& leaf, Emu width,
                       std::uint32_t notesBefore, std::uint32_t fromOffset, const LineRoom& room) {
    if (!leaf.paragraph) {
        Flow result = get(document, derived, leaf, width, notesBefore);
        Line line = *result.layout->lines.front();
        while (const std::optional<Emu> below = room.below(room.top + line.above, line.height, 0, width))
            line.above = *below - room.top;
        result.layout = std::make_shared<const ParagraphLayout>(
            ParagraphLayout{{std::make_shared<const Line>(std::move(line))}});
        return result;
    }
    Entry entry = entryOf(document, derived, leaf, notesBefore);
    entry.flow.layout = std::make_shared<const ParagraphLayout>(
        breakLinesAround(inputOf(entry), remembering_, width, fromOffset, room));
    return entry.flow;
}

ContentWidths FlowCache::widths(const Document& document, const DerivedData& derived, const Leaf& leaf) {
    Entry entry = entryOf(document, derived, leaf, 0);
    entry.noteFormat = NumberFormat::Decimal; // columns do not depend on the numbers of notes
    const Ref<Entry> known = lines_->find(**leaf.paragraph);
    const bool isSame = known && hasSameText(*known, entry);
    if (isSame && known->content)
        return *known->content;
    const ContentWidths result = contentWidths(inputOf(entry), shaperFor(leaf));
    if (isSame) {
        entry = *known;
    } else {
        entry.bytes = sizeOf(**leaf.paragraph, *entry.flow.content);
    }
    entry.content = result;
    lines_->put(std::make_shared<const Entry>(std::move(entry)), document);
    return result;
}

bool FlowCache::isHidden(const Document& document, const DerivedData& derived, const Leaf& leaf) {
    if (!leaf.paragraph)
        return false;
    const Paragraph& paragraph = **leaf.paragraph;
    return resolver_.run(document, paragraph.props, paragraph.mark.props, leaf.place)
               ->hidden.value_or(false) &&
           content(document, derived, leaf)->text.empty();
}

Ref<ParagraphProps> FlowCache::props(const Document& document, const Leaf& leaf) {
    return leaf.paragraph ? resolver_.paragraph(document, (*leaf.paragraph)->props, leaf.place)
                          : emptyOf<ParagraphProps>();
}

Emu FlowCache::textWidth(const InlineContent& content, std::uint32_t begin, std::uint32_t end) {
    std::vector<StyledSpan> spans;
    for (StyledSpan span : content.spans)
        if (span.begin < end && span.end > begin) {
            span.begin = std::max(span.begin, begin) - begin;
            span.end = std::min(span.end, end) - begin;
            spans.push_back(std::move(span));
        }
    const Ref<ShapedText> shaped = shaper_.shape(std::u16string_view(content.text).substr(begin, end - begin),
                                                 spans, Direction::LeftToRight);
    Emu result = 0;
    for (const Cluster& cluster : shaper_.clusters(*shaped))
        result += cluster.advance;
    return result;
}

Ref<InlineContent> FlowCache::content(const Document& document, const DerivedData& derived,
                                      const Leaf& leaf) {
    return contents_.get(document, *leaf.paragraph, derived, RevisionView::AllMarkup, resolver_, leaf.place);
}

// Three lines of the default font high, with as much of the label as there is room for.
Ref<Line> FlowCache::boxFor(const Document& document, const OpaqueBlock& block, Emu width) {
    const Ref<RunProps> look = resolver_.run(document, emptyOf<ParagraphProps>(), emptyOf<RunProps>());
    StyledSpan span = spanFor(*look, FontSlot::Ascii);
    const std::u16string& label = block.xml->label.empty() ? block.xml->plainText : block.xml->label;
    span.end = static_cast<std::uint32_t>(label.size());
    const FontMetrics metrics = shaper_.metrics(span.font);
    const Ref<ShapedText> shaped = shaper_.shape(label, {&span, 1}, Direction::LeftToRight);
    Emu used = 0;
    std::uint32_t end = 0;
    for (const Cluster& cluster : shaper_.clusters(*shaped)) {
        end = cluster.begin;
        used += cluster.advance;
        if (used > width)
            break;
        end = span.end;
    }
    LinePart part;
    part.kind = LinePart::Kind::Object;
    part.width = width;
    part.shown = label.substr(0, end);
    part.glyphs = shaper_.line(*shaped, 0, end);
    Line line;
    line.height = part.height = 3 * (metrics.ascent + metrics.descent + metrics.leading);
    line.baseline = line.height;
    line.parts.push_back(std::move(part));
    return std::make_shared<const Line>(std::move(line));
}

} // namespace de
