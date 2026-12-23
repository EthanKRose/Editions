#include "layout/page_builder.h"

#include "core/style/resolver.h"
#include "layout/line_breaker.h"
#include "layout/run_font.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// A block that holds no others: a paragraph or an opaque block. The document keeps it alive.
struct Leaf {
    const Ref<Paragraph>* paragraph = nullptr; // null: an opaque block
    const OpaqueBlock* opaque = nullptr;
    TablePlace place = {};
    std::size_t section = 0; // an index in Leaves::sections

    BlockId id() const { return paragraph ? (*paragraph)->id : opaque->id; }
};

// All leaves of the body in reading order. This is how M2 shows tables: each cell below the one before it.
struct Leaves {
    std::vector<Leaf> all;
    std::vector<Ref<SectionProps>> sections;

    explicit Leaves(const Document& document) {
        add(document.stories->body()->blocks, {});
        sections.push_back(document.finalSection);
    }

private:
    // Recurses with the nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
    void add(const BlockList& blocks, const TablePlace& place) {
        for (const Block& block : blocks)
            std::visit([&](const auto& node) { addNode(node, place); }, block);
    }
    void addNode(const Ref<Paragraph>& node, const TablePlace& place) {
        all.push_back({&node, nullptr, place, sections.size()});
        if (node->mark.sectionBreak)
            sections.push_back(node->mark.sectionBreak);
    }
    void addNode(const Ref<OpaqueBlock>& node, const TablePlace& place) {
        all.push_back({nullptr, node.get(), place, sections.size()});
    }
    void addNode(const Ref<FieldBlock>& node, const TablePlace& place) { add(node->children, place); }
    void addNode(const Ref<Wrapper>& node, const TablePlace& place) { add(node->children, place); }
    void addNode(const Ref<Table>& node, const TablePlace& /*around*/) {
        TablePlace place{node->props, 0, static_cast<std::uint32_t>(node->rows.size()), 0, 1};
        for (const Ref<Row>& row : node->rows) {
            place.column = 0;
            place.columns = static_cast<std::uint32_t>(row->cells.size());
            for (const Ref<Cell>& cell : row->cells) {
                add(cell->children, place);
                ++place.column;
            }
            ++place.row;
        }
    }
};

// The page of a section, before anything is on it. A size that makes no sense is that of Word, and margins
// that leave no room are none.
PageLayout emptyPage(const SectionProps& section) {
    const auto size = [](std::optional<Emu> asked, Emu usual) {
        return asked.value_or(0) > 0 ? limited(*asked) : usual;
    };
    const auto margin = [](std::optional<Emu> asked) { // a negative one is as wide, but ignores the header
        return std::abs(limited(asked.value_or(fromPoints(72)), -maxLength));
    };
    PageLayout page;
    page.width = size(section.pageWidth, fromPoints(612));
    page.height = size(section.pageHeight, fromPoints(792));
    const Emu left = margin(section.marginLeft) + limited(section.gutter.value_or(0));
    const Emu top = margin(section.marginTop);
    page.body.rect = {left, top, page.width - left - margin(section.marginRight),
                      page.height - top - margin(section.marginBottom)};
    if (page.body.rect.width <= 0) {
        page.body.rect.x = 0;
        page.body.rect.width = page.width;
    }
    if (page.body.rect.height <= 0) {
        page.body.rect.y = 0;
        page.body.rect.height = page.height;
    }
    return page;
}

class Builder {
public:
    Builder(const Document& document, const DerivedData& derived, TextShaper& shaper)
        : document_(document), derived_(derived), shaper_(shaper), leaves_(document) {}

    LayoutState build() {
        LayoutState result{document_, {}};
        startPage();
        while (step(result.pages)) {
        }
        return result;
    }

private:
    // A line of a leaf, or the end of the document.
    struct Place {
        std::size_t leaf = 0, line = 0;
        bool operator==(const Place&) const = default;
    };
    // A leaf with its lines.
    struct Flow {
        Ref<ParagraphProps> props;
        Ref<InlineContent> content; // null for a box
        ParagraphLayout layout;
        std::uint32_t notesBefore = 0;
    };
    // The lines of one leaf on the page, from this one on.
    struct Piece {
        Place first;
        Emu y = 0; // in the body
        std::size_t lines = 0;
    };

    // ---- Pages ----

    // Puts the next leaf, or what fits of it, on the page. False at the end of the document.
    bool step(std::vector<Ref<PageLayout>>& pages) {
        const bool isEmpty = pieces_.empty();
        if (at_.leaf == leaves_.all.size()) {
            if (!isEmpty || pages.empty())
                endPage(pages, at_, true);
            return false;
        }
        const bool isNew = at_.line == 0;
        // The section goes first: the lines of a leaf are made for the page that is being filled.
        if (isNew && !isEmpty &&
            (leaves_.all[at_.leaf].section != leaves_.all[at_.leaf - 1].section ||
             flowOf(at_.leaf).props->pageBreakBefore.value_or(false))) {
            endPage(pages, at_, true);
            return true;
        }
        const Flow& flow = flowOf(at_.leaf);
        const std::vector<Ref<Line>>& lines = flow.layout.lines;
        const Emu height = page_.body.rect.height;
        if (isNew && !isEmpty)
            y_ += spaceBetween(flowOf(at_.leaf - 1).props.get(), *flow.props);
        else if (isNew && page_.start.isAfterBreak)
            y_ = std::clamp<Emu>(height - lines.front()->height, 0, spaceBetween(nullptr, *flow.props));

        Piece piece{at_, y_, 0};
        for (std::size_t i = at_.line; i < lines.size(); ++i) {
            const bool hasLine = !isEmpty || piece.lines > 0;
            if (hasLine && mayBreakBefore({at_.leaf, i}))
                lastBreak_ = {at_.leaf, i};
            if (hasLine && y_ + lines[i]->height > height) {
                if (piece.lines > 0)
                    pieces_.push_back(piece);
                endPage(pages, lastBreak_.value_or(Place{at_.leaf, i}), false);
                return true;
            }
            y_ += lines[i]->height;
            ++piece.lines;
            if (lines[i]->endsPage) {
                pieces_.push_back(piece);
                endPage(pages, i + 1 < lines.size() ? Place{at_.leaf, i + 1} : Place{at_.leaf + 1, 0}, true);
                return true;
            }
        }
        pieces_.push_back(piece);
        at_ = {at_.leaf + 1, 0};
        return true;
    }

    // Whether the rules for keeping together let a page end before this line, which is not the first of it.
    bool mayBreakBefore(const Place& place) {
        if (place.line == 0)
            return !flowOf(place.leaf - 1).props->keepWithNext.value_or(false);
        const Flow& flow = flowOf(place.leaf);
        constexpr std::size_t least = 2; // lines on each side
        const bool isControlled = flow.props->widowControl.value_or(false);
        return !flow.props->keepLinesTogether.value_or(false) &&
               (!isControlled || (place.line >= least && flow.layout.lines.size() - place.line >= least));
    }

    // Finishes the page with what is before `next`, and begins the next one there.
    void endPage(std::vector<Ref<PageLayout>>& pages, const Place& next, bool isBreak) {
        for (Piece& piece : pieces_) {
            if (piece.first.leaf > next.leaf ||
                (piece.first.leaf == next.leaf && piece.first.line >= next.line))
                break;
            if (piece.first.leaf == next.leaf)
                piece.lines = std::min(piece.lines, next.line - piece.first.line);
            page_.items.push_back({{page_.body.rect.x, page_.body.rect.y + piece.y}, fragmentOf(piece)});
        }
        page_.end = checkpointAt(next, isBreak);
        const Checkpoint start = page_.end;
        pages.push_back(std::make_shared<const PageLayout>(std::move(page_)));
        while (firstFlow_ < next.leaf && !flows_.empty()) {
            flows_.pop_front();
            ++firstFlow_;
        }
        at_ = next;
        startPage(start);
    }

    void startPage() { startPage(checkpointAt(at_, true)); }
    void startPage(const Checkpoint& start) {
        page_ = emptyPage(start.section ? *start.section : *emptyOf<SectionProps>());
        page_.start = start;
        pieces_.clear();
        lastBreak_.reset();
        y_ = 0;
    }

    Checkpoint checkpointAt(const Place& place, bool isAfterBreak) {
        Checkpoint result;
        result.isAfterBreak = isAfterBreak;
        result.notesBefore = notes_;
        if (place.leaf == leaves_.all.size())
            return result;
        const Leaf& leaf = leaves_.all[place.leaf];
        result.block = leaf.id();
        result.section = leaves_.sections[leaf.section];
        if (firstFlow_ + flows_.size() <= place.leaf) // not reached yet, so notes_ counts up to it
            return result;
        const Flow& flow = flowOf(place.leaf);
        result.offset = flow.layout.lines[place.line]->begin;
        result.linesBefore = static_cast<std::uint32_t>(place.line);
        result.notesBefore = flow.notesBefore + notesIn(flow, result.offset);
        return result;
    }

    Ref<Fragment> fragmentOf(const Piece& piece) {
        const Flow& flow = flowOf(piece.first.leaf);
        Fragment result{
            leaves_.all[piece.first.leaf].id(), flow.content ? flow.props : nullptr, flow.content, {}};
        result.lines.reserve(piece.lines);
        Emu y = 0;
        for (std::size_t i = 0; i < piece.lines; ++i) {
            const Ref<Line>& line = flow.layout.lines[piece.first.line + i];
            result.lines.push_back({y, line});
            y += line->height;
        }
        return std::make_shared<const Fragment>(std::move(result));
    }

    // ---- Lines ----

    // The lines of a leaf of this page, or of the one behind them. They are kept until the page ends, since
    // they may go to the next one.
    const Flow& flowOf(std::size_t leaf) {
        if (leaf == firstFlow_ + flows_.size()) {
            flows_.push_back(makeFlow(leaves_.all[leaf]));
            notes_ += notesIn(flows_.back(), 0xFFFFFFFF);
        }
        return flows_[leaf - firstFlow_];
    }

    // The numbered notes before this offset.
    static std::uint32_t notesIn(const Flow& flow, std::uint32_t end) {
        std::uint32_t result = 0;
        if (flow.content)
            for (const InlineItem& item : flow.content->items)
                result += item.offset < end && item.isNumberedNote() ? 1U : 0U;
        return result;
    }

    Flow makeFlow(const Leaf& leaf) {
        Flow result;
        result.notesBefore = notes_;
        if (!leaf.paragraph) {
            result.props = emptyOf<ParagraphProps>();
            result.layout.lines = {boxFor(*leaf.opaque)};
            return result;
        }
        const Paragraph& paragraph = **leaf.paragraph;
        result.props = resolver_.paragraph(document_, paragraph.props, leaf.place);
        result.content = std::make_shared<const InlineContent>(
            inlineContent(document_, paragraph, derived_, RevisionView::AllMarkup, resolver_, leaf.place));
        const Ref<RunProps> mark =
            resolver_.run(document_, paragraph.props, paragraph.mark.props, leaf.place);
        const ListLabel* label = derived_.label(paragraph.id);
        const Ref<RunProps> look =
            label ? resolver_.label(document_, paragraph.props, paragraph.mark.props, leaf.place) : nullptr;
        result.layout = breakLines({*result.content, *result.props, *mark, label, look.get(),
                                    document_.settings->defaultTabStop, notes_},
                                   shaper_, page_.body.rect.width);
        return result;
    }

    // Three lines of the default font high, with as much of the label as there is room for.
    Ref<Line> boxFor(const OpaqueBlock& block) {
        const Ref<RunProps> look = resolver_.run(document_, emptyOf<ParagraphProps>(), emptyOf<RunProps>());
        StyledSpan span = spanFor(*look, FontSlot::Ascii);
        const std::u16string& label = block.xml->label.empty() ? block.xml->plainText : block.xml->label;
        span.end = static_cast<std::uint32_t>(label.size());
        const FontMetrics metrics = shaper_.metrics(span.font);
        LinePart part;
        part.kind = LinePart::Kind::Object;
        part.width = page_.body.rect.width;
        const Ref<ShapedText> shaped = shaper_.shape(label, {&span, 1}, Direction::LeftToRight);
        Emu width = 0;
        std::uint32_t end = 0;
        for (const Cluster& cluster : shaper_.clusters(*shaped)) {
            end = cluster.begin;
            width += cluster.advance;
            if (width > part.width)
                break;
            end = span.end;
        }
        part.glyphs = shaper_.line(*shaped, 0, end);
        Line line;
        line.height = part.height = 3 * (metrics.ascent + metrics.descent + metrics.leading);
        line.baseline = line.height;
        line.parts.push_back(std::move(part));
        return std::make_shared<const Line>(std::move(line));
    }

    const Document& document_;
    const DerivedData& derived_;
    TextShaper& shaper_;
    StyleResolver resolver_;
    const Leaves leaves_;

    std::deque<Flow> flows_; // of the leaves from firstFlow_ on
    std::size_t firstFlow_ = 0;
    std::uint32_t notes_ = 0; // numbered ones in all leaves up to the last in flows_

    // The page being filled.
    PageLayout page_;
    std::vector<Piece> pieces_;
    Emu y_ = 0;                      // the end of the last line, in the body
    std::optional<Place> lastBreak_; // the last place on it where the rules let it end
    Place at_;                       // what comes next
};

} // namespace

LayoutState layoutAll(const Document& document, const DerivedData& derived, TextShaper& shaper) {
    return Builder(document, derived, shaper).build();
}

} // namespace de
