#include "core/commands/slice.h"

#include "core/commands/accept_changes.h"
#include "core/commands/cell_selection.h"
#include "core/commands/draft.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>

namespace de {

namespace {

// The way from a node down to the paragraph with an end of the selection: the index at each level. Empty at
// the paragraph itself, nothing in a node without that end.
using Way = std::optional<std::span<const std::size_t>>;

std::vector<std::size_t> wayTo(const BlockPath& path) {
    std::vector<std::size_t> result;
    for (const BlockPath::Level& level : path.levels | std::views::reverse)
        result.push_back(level.index);
    return result;
}

// Cuts the selected part out of a tree. Recurses with the nesting of blocks, which importers and commands cap
// (SPEC 5.5, 8.6).
class Cutter {
public:
    explicit Cutter(const Range& range) : range_(range) {}

    // From one way on, or from the start, and up to the other, or to the end.
    std::vector<Block> blocks(const BlockList& list, const Way& from, const Way& to) const {
        std::vector<Block> result;
        std::size_t index = 0;
        for (const Block& block : list) {
            const std::size_t at = index++;
            if (from && at < from->front())
                continue;
            if (to && at > to->front())
                break;
            const Way fromInside = inside(from, at);
            const Way toInside = inside(to, at);
            if (!fromInside && !toInside) {
                result.push_back(block);
                continue;
            }
            std::ranges::move(
                std::visit([&](const auto& node) { return part(node, fromInside, toInside); }, block),
                std::back_inserter(result));
        }
        return result;
    }

    // The part of the paragraph that is selected. An end without its mark is no end of a section.
    Block paragraph(const Ref<Paragraph>& node) const {
        const Paragraph& old = *node;
        const bool isLast = old.id == range_.to.block;
        const auto length = static_cast<std::uint32_t>(old.text.size());
        const std::uint32_t start = old.id == range_.from.block ? range_.from.offset : 0;
        const std::uint32_t end = isLast ? range_.to.offset : length;
        if (start == 0 && end == length && !(isLast && (old.mark.marks || old.mark.sectionBreak)))
            return node;
        Paragraph result;
        result.id = old.id;
        setAttrs(result, attrsOf(old));
        InlineSlice content = sliceOf(old, start, end);
        result.text = std::move(content.text);
        result.runs = std::move(content.runs);
        result.objects = std::move(content.objects);
        if (isLast) {
            result.mark.marks = nullptr;
            result.mark.sectionBreak = nullptr;
        }
        return std::make_shared<const Paragraph>(std::move(result));
    }

private:
    // The rest of the way in the child at the index.
    static Way inside(const Way& way, std::size_t index) {
        return way && way->front() == index ? Way(way->subspan(1)) : Way();
    }

    std::vector<Block> part(const Ref<Paragraph>& node, const Way& /*from*/, const Way& /*to*/) const {
        return {paragraph(node)};
    }
    std::vector<Block> part(const Ref<OpaqueBlock>& /*node*/, const Way& /*from*/, const Way& /*to*/) const {
        return {}; // never: no end is in one
    }
    std::vector<Block> part(const Ref<Wrapper>& node, const Way& from, const Way& to) const {
        return blocks(node->children, from, to);
    }
    std::vector<Block> part(const Ref<FieldBlock>& node, const Way& from, const Way& to) const {
        return blocks(node->children, from, to);
    }
    std::vector<Block> part(const Ref<Table>& node, const Way& from, const Way& to) const {
        if (from && to && (*from)[0] == (*to)[0] && (*from)[1] == (*to)[1]) // in one cell
            return blocks(node->rows[(*from)[0]]->cells[(*from)[1]]->children, from->subspan(2),
                          to->subspan(2));
        Table result = *node;
        result.rows.clear();
        for (std::size_t i = from ? from->front() : 0; i < (to ? to->front() + 1 : node->rows.size()); ++i)
            result.rows.push_back(row(node->rows[i], inside(from, i), inside(to, i)));
        return {repairTable(std::make_shared<const Table>(std::move(result)))};
    }

    // All cells, of which those outside the selection are empty.
    Ref<Row> row(const Ref<Row>& old, const Way& from, const Way& to) const {
        if (!from && !to)
            return old;
        Row result = *old;
        for (std::size_t i = 0; i < result.cells.size(); ++i) {
            const Way fromInside = inside(from, i);
            const Way toInside = inside(to, i);
            const bool isOutside = (from && i < from->front()) || (to && i > to->front());
            if (!isOutside && !fromInside && !toInside)
                continue;
            Cell cell = *result.cells[i];
            std::vector<Block> left;
            if (!isOutside)
                left = blocks(cell.children, fromInside, toInside);
            if (left.empty() || std::holds_alternative<Ref<Table>>(left.back())) // the selection ends in that
                left.push_back(emptied(cell.children));
            cell.children = BlockList(left);
            result.cells[i] = std::make_shared<const Cell>(std::move(cell));
        }
        return std::make_shared<const Row>(std::move(result));
    }

    // One paragraph that looks like the last one, whose ID it has.
    static Block emptied(const BlockList& children) {
        const Paragraph* last = nullptr;
        walk(children, [&last](BlockId /*id*/, const Paragraph* each) {
            if (each)
                last = each;
        });
        Paragraph result;
        result.id = last->id;
        setAttrs(result, attrsOf(*last));
        result.propsChange = nullptr;
        result.mark.marks = nullptr;
        return std::make_shared<const Paragraph>(std::move(result));
    }

    Range range_;
};

// Whether the range is all of a story and over more than one paragraph, so that nothing is partly covered.
bool isWholeStory(const Document& document, const Range& range) {
    const Ref<Paragraph> last = findParagraph(document, range.to.block);
    return range.from.block != range.to.block && range.from.offset == 0 &&
           range.to.offset == last->text.size() && !placeBefore(document, range.from.block) &&
           !placeAfter(document, range.to.block);
}

// The selected blocks. That of the last end is there also if nothing in it is selected.
std::vector<Block> blocksIn(const Document& document, const Range& range, const BlockPath& from,
                            const BlockPath& to) {
    const Cutter cutter(range);
    const BlockList& all = from.story->blocks;
    if (isWholeStory(document, range)) {
        std::vector<Block> result(all.begin(), all.end());
        if (const auto* last = std::get_if<Ref<Paragraph>>(&result.back()))
            result.back() = cutter.paragraph(*last);
        return result;
    }
    const std::vector<std::size_t> fromWay = wayTo(from);
    const std::vector<std::size_t> toWay = wayTo(to);
    return cutter.blocks(all, Way(fromWay), Way(toWay));
}

// Calls visit(note) for the references to notes among the objects, those in saved field results included.
template <class Visit> void eachNote(const std::vector<InlineObject>& objects, const Visit& visit) {
    for (const InlineObject& object : objects) {
        if (const auto* note = std::get_if<Ref<NoteRef>>(&object))
            visit(**note);
        else if (const auto* field = std::get_if<Ref<Field>>(&object))
            eachNote((*field)->cached.objects, visit);
    }
}

// Finds what the blocks of a slice refer to: stories, comments and anchors.
class Collector {
public:
    Collector(const Document& document, const Range& range) : document_(document) {
        for (const Paragraph* paragraph : paragraphsIn(document, range))
            selected_.insert(paragraph->id);
        range_ = range;
    }
    // For whole cells, so that no range cuts one of these paragraphs.
    Collector(const Document& document, std::unordered_set<BlockId> paragraphs)
        : document_(document), selected_(std::move(paragraphs)) {}

    // The slice's content without styles and numbering; `body` is its body.
    Document collect(Story body) {
        seen_.insert(body.id);
        stories_.push_back(std::make_shared<const Story>(std::move(body)));
        // Anchors in notes and comments may name more comments, so this goes on until nothing is new.
        for (std::size_t i = 0; i < stories_.size(); ++i) {
            const Ref<Story> story = stories_[i];
            std::unordered_set<BlockId> inside;
            walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
                if (!paragraph)
                    return;
                inside.insert(id);
                eachNote(paragraph->objects, [this](const NoteRef& note) { addStory(note.story); });
            });
            addAnchors(i == 0 ? selected_ : inside, i == 0);
        }
        Document result;
        result.stories = std::make_shared<const StoryMap>(std::move(stories_));
        result.anchors = std::make_shared<const AnchorTable>(std::move(anchors_));
        result.comments = std::make_shared<const CommentTable>(std::move(comments_));
        return result;
    }

private:
    void addStory(StoryId id) {
        const Ref<Story> story = document_.stories->find(id);
        if (story && seen_.insert(id).second)
            stories_.push_back(story);
    }

    void addThread(CommentId root) {
        if (!threads_.insert(root).second)
            return;
        for (const Comment& comment : document_.comments->all()) {
            if (comment.id != root && comment.parent != root)
                continue;
            comments_.push_back(comment);
            addStory(comment.story);
        }
    }

    // Those with both ends in these paragraphs, and in the selection if they are those of the body.
    void addAnchors(const std::unordered_set<BlockId>& paragraphs, bool isBody) {
        const auto isInside = [&](Position place) {
            return paragraphs.contains(place.block) &&
                   (!isBody || ((place.block != range_.from.block || place.offset >= range_.from.offset) &&
                                (place.block != range_.to.block || place.offset <= range_.to.offset)));
        };
        for (std::size_t i = 0; i < document_.anchors->size(); ++i) {
            const Anchor& anchor = document_.anchors->anchors()[i];
            if (!isInside(anchor.start) || !isInside(anchor.end))
                continue;
            AnchorRecord record = document_.anchors->at(i);
            if (isBody)
                for (Position* end : {&record.anchor.start, &record.anchor.end})
                    if (end->block == range_.from.block)
                        end->offset -= range_.from.offset;
            if (anchor.kind == AnchorKind::CommentRange)
                addThread(record.payload->comment);
            anchors_.push_back(std::move(record));
        }
    }

    const Document& document_;
    Range range_ = {};
    std::unordered_set<BlockId> selected_;
    std::unordered_set<StoryId> seen_;
    std::unordered_set<CommentId> threads_;
    std::vector<Ref<Story>> stories_;
    std::vector<Comment> comments_;
    std::vector<AnchorRecord> anchors_;
};

const Paragraph* asParagraph(const Block& block) {
    const auto* paragraph = std::get_if<Ref<Paragraph>>(&block);
    return paragraph ? paragraph->get() : nullptr;
}

} // namespace

bool Slice::isEmpty() const {
    const Ref<Story> body = content.stories->body();
    return !body || body->blocks.empty();
}

Slice copySlice(const Document& document, const Selection& selection) {
    const std::optional<Range> range = rangeBetween(document, selection.anchor, selection.head);
    if (!range || range->isEmpty())
        return {};
    const std::optional<BlockPath> from = findNode(document, range->from.block);
    const std::optional<BlockPath> to = findNode(document, range->to.block);
    if (!from || !to) // never: they are in the range
        return {};
    const StoryId story = from->story->id;

    const std::optional<SelectedCells> cells = selectedCells(document, selection);

    Slice result;
    if (cells) {
        std::unordered_set<BlockId> inCells = paragraphsOf(*cells);
        const Position inside{*inCells.begin(), 0};
        Draft part(Collector(document, std::move(inCells))
                       .collect({story, StoryKind::Body, BlockList(std::vector<Block>{tableOf(*cells)}), {}}),
                   inside);
        // A field need not have all its markers in them although the first and the last one are there.
        deleteLoneMarkers(part, document, true);
        result.content = part.document();
    } else {
        result.content =
            Collector(document, *range)
                .collect({story, StoryKind::Body, BlockList(blocksIn(document, *range, *from, *to)), {}});
    }
    result.content.styles = document.styles;
    result.content.numbering = document.numbering;
    result.content.id = document.id;
    const Paragraph* last = asParagraph(result.content.stories->body()->blocks.back());
    const bool endsInParagraph = last && last->id == range->to.block;
    acceptChanges(result.content);

    const BlockList& blocks = result.content.stories->body()->blocks;
    last = asParagraph(blocks.back());
    result.openEnd = last && endsInParagraph;
    if (result.openEnd && last->text.empty() && blocks.size() > 1) {
        // Only the end of the paragraph before this one is selected. A step, so that anchors follow.
        Draft draft(result.content, {});
        draft.add(ReplaceChildren{story, blocks.size() - 1, 1, {}});
        result.content = draft.document();
        result.openEnd = false;
    }
    const Ref<Paragraph> end = findParagraph(document, range->to.block);
    result.isAllText = result.openEnd && result.content.stories->body()->blocks.size() == 1 &&
                       range->from.offset == 0 && range->to.offset == end->text.size();
    return result;
}

} // namespace de
