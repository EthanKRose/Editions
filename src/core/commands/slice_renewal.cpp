#include "core/commands/slice_renewal.h"

#include "core/base/document_limits.h"
#include "core/commands/comments.h"
#include "core/commands/draft.h"
#include "core/commands/slice_definitions.h"
#include "core/commands/tables.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

// Everything here that takes blocks or objects recurses with their nesting, which checkSlice() has limited.

namespace de {

namespace {

// --- Field markers

// The new pair of each field, or nothing if its markers must go.
using Pairs = std::unordered_map<PairId, std::optional<PairId>>;

class FieldScan {
public:
    // To another document no marker goes: its XML may hold deleted text and names, and refer to a part of a
    // package.
    explicit FieldScan(bool isSame) : isSame_(isSame) {}

    void add(const std::vector<InlineObject>& objects) {
        for (const InlineObject& object : objects) {
            if (const auto* field = std::get_if<Ref<Field>>(&object)) {
                add((*field)->cached.objects);
                continue;
            }
            const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object);
            if (!opaque || (*opaque)->role == MarkerRole::None)
                continue;
            const OpaqueInline& marker = **opaque;
            const auto [found, isFirst] = groups_.try_emplace(marker.pair);
            if (isFirst)
                order_.push_back(marker.pair);
            Group& group = found->second;
            group.isComplete = group.isComplete && mayFollow(group.last, marker.role);
            group.last = marker.role;
        }
    }
    Pairs pairs(IdSource& ids, DropReport& dropped) const {
        Pairs result;
        for (const PairId pair : order_) {
            const Group& group = groups_.at(pair);
            const bool stays =
                isSame_ && pair != PairId{} && group.isComplete && group.last == MarkerRole::FieldEnd;
            result.emplace(pair, stays ? std::optional(ids.next<PairId>()) : std::nullopt);
            if (!stays)
                ++dropped[Dropped::Field];
        }
        return result;
    }

private:
    struct Group {
        MarkerRole last = MarkerRole::None;
        bool isComplete = true; // so far, as mayFollow() says
    };
    bool isSame_;
    std::unordered_map<PairId, Group> groups_;
    std::vector<PairId> order_; // as read, so that IDs are the same each time
};

// --- New IDs and references

class Renewal {
public:
    Renewal(const Document& source, const Document& target, IdSource& ids, BookmarkNames& newNames)
        : source_(source), target_(target), ids_(ids), isSame_(source.id == target.id),
          definitions_(source, target, ids, dropped_), bookmarks_(source, target, newNames) {
        for (std::size_t i = 0; i < source.anchors->size(); ++i)
            anchorsAt_[source.anchors->anchors()[i].start.block].push_back(i);
        for (const Comment& comment : source.comments->all())
            if (comment.parent)
                replies_[*comment.parent].push_back(&comment);
    }

    // `kind`: of the story that the blocks go into.
    PreparedSlice prepare(const Story& body, Sections sections, StoryKind kind) {
        PreparedSlice result;
        result.blocks = copyStory(body.blocks, sections, kind);
        // Comments in a story may add more of them.
        for (std::size_t i = 0; i < waiting_.size(); ++i) {
            const auto [old, id] = waiting_[i];
            Story copy{id, old->kind, BlockList(copyStory(old->blocks, Sections::Nowhere, old->kind)), {}};
            copy.hasNumber = old->hasNumber;
            if (isSame_)
                copy.numberLook = old->numberLook;
            stories_.emplace_back(SetPart{SetStory{std::make_shared<const Story>(std::move(copy))}});
        }
        result.definitions = definitions_.steps();
        std::ranges::move(stories_, std::back_inserter(result.definitions));
        if (!comments_.empty()) {
            const auto old = target_.comments->all();
            comments_.insert(comments_.begin(), old.begin(), old.end());
            result.definitions.emplace_back(
                SetPart{std::make_shared<const CommentTable>(std::move(comments_))});
        }
        // shortcut: one step for each note and one for each anchor, and each SetAnchor walks the document, so
        // thousands of them take up to a second. Add a step that sets many at once when an import or a
        // measurement needs it.
        result.anchors = std::move(anchors_);
        result.dropped = std::move(dropped_);
        return result;
    }

private:
    std::vector<Block> copyStory(const BlockList& all, Sections sections, StoryKind kind) {
        // Controls and opaque blocks depend on their package.
        const BlockList blocks = isSame_ ? all : withoutUnpasteable(all, false, dropped_);
        kind_ = kind;
        FieldScan fields(isSame_);
        walk(blocks, [&fields](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph)
                fields.add(paragraph->objects);
        });
        pairs_ = fields.pairs(ids_, dropped_);
        const std::size_t first = order_.size();
        std::vector<Block> result = list(blocks, sections);
        for (std::size_t i = first; i < order_.size(); ++i)
            if (const auto found = anchorsAt_.find(order_[i]); found != anchorsAt_.end())
                for (const std::size_t index : found->second)
                    anchor(source_.anchors->at(index));
        return result;
    }

    // --- Blocks

    std::vector<Block> list(const BlockList& blocks, Sections sections) {
        std::vector<Block> result;
        const Block* last = blocks.empty() ? nullptr : &blocks.back();
        for (const Block& block : blocks) {
            const bool isNowhere = sections == Sections::LastParagraph && &block != last;
            std::visit(
                [&](const auto& node) { add(result, *node, isNowhere ? Sections::Nowhere : sections); },
                block);
        }
        return result;
    }

    // A copy with a new ID.
    template <class Node> Node renewed(const Node& node) {
        Node result = node;
        result.id = ids_.next<BlockId>();
        return result;
    }
    template <class Node> static Ref<Node> shared(Node node) {
        return std::make_shared<const Node>(std::move(node));
    }

    void add(std::vector<Block>& to, const OpaqueBlock& old, Sections /*sections*/) {
        to.emplace_back(shared(renewed(old)));
    }
    void add(std::vector<Block>& to, const Wrapper& old, Sections sections) {
        Wrapper result = renewed(old);
        result.children = BlockList(list(old.children, sections));
        to.emplace_back(shared(std::move(result)));
    }
    void add(std::vector<Block>& to, const FieldBlock& old, Sections sections) {
        FieldBlock result = renewed(old);
        result.children = BlockList(
            list(old.children, sections == Sections::Nowhere ? Sections::Nowhere : Sections::LastParagraph));
        FieldSpec spec = *old.field;
        definitions_.clean(spec.unknown);
        bookmarks_.renameIn(spec);
        if (spec != *old.field)
            result.field = shared(std::move(spec));
        to.emplace_back(shared(std::move(result)));
    }
    void add(std::vector<Block>& to, const Table& old, Sections /*sections*/) {
        Table result = renewed(old);
        result.props = definitions_.renewed(old.props);
        for (Ref<Row>& each : result.rows) {
            Row row = renewed(*each);
            row.props = definitions_.renewed(row.props);
            dropShells(row.shells);
            for (Ref<Cell>& held : row.cells) {
                Cell cell = renewed(*held);
                cell.props = definitions_.renewed(cell.props);
                dropShells(cell.shells);
                cell.children = BlockList(list(cell.children, Sections::Nowhere));
                held = shared(std::move(cell));
            }
            each = shared(std::move(row));
        }
        lastShells_.clear();
        to.emplace_back(repairTable(shared(std::move(result))));
    }
    // Neighbours that share a control count once.
    void dropShells(std::vector<Ref<OpaqueXml>>& shells) {
        if (isSame_)
            return;
        for (const Ref<OpaqueXml>& shell : shells)
            if (lastShells_.insert(shell).second)
                ++dropped_[Dropped::ContentControl];
        shells.clear();
    }

    void add(std::vector<Block>& to, const Paragraph& old, Sections sections) {
        Paragraph result;
        result.id = ids_.next<BlockId>();
        Place place;
        InlineSlice now = content(old.text, old.runs, old.objects, &place.removed);
        result.text = std::move(now.text);
        result.runs = std::move(now.runs);
        result.objects = std::move(now.objects);
        result.props = definitions_.renewed(old.props);
        result.mark.props = definitions_.renewed(old.mark.props);
        if (old.mark.sectionBreak) {
            if (sections == Sections::Nowhere)
                ++dropped_[Dropped::SectionBreak];
            else
                result.mark.sectionBreak = section(old.mark.sectionBreak);
        }
        place.now = shared(std::move(result));
        to.emplace_back(place.now);
        if (places_.try_emplace(old.id, std::move(place)).second)
            order_.push_back(old.id);
    }

    // Headers and footers are not in a slice, so only those that the target has itself stay.
    Ref<SectionProps> section(const Ref<SectionProps>& old) {
        SectionProps result = *old;
        bool isLosing = false;
        for (std::optional<StoryId>* id : {&result.headerDefault, &result.headerFirst, &result.headerEven,
                                           &result.footerDefault, &result.footerFirst, &result.footerEven}) {
            if (*id && !(isSame_ && target_.stories->find(**id))) {
                id->reset();
                isLosing = true;
            }
        }
        if (isLosing)
            ++dropped_[Dropped::HeadersAndFooters];
        return definitions_.clean(result.unknown) || isLosing ? shared(std::move(result)) : old;
    }

    // --- Inside a paragraph

    // `removed`: gets the offsets of the objects that go.
    InlineSlice content(const std::u16string& text, const std::vector<Run>& runs,
                        const std::vector<InlineObject>& objects, std::vector<std::uint32_t>* removed) {
        InlineSlice result;
        result.text.reserve(text.size());
        std::uint32_t at = 0;
        std::size_t object = 0;
        for (const Run& old : runs) {
            const std::size_t start = result.text.size();
            for (; at < old.end; ++at) {
                if (text[at] == objectCharacter) {
                    std::optional<InlineObject> now = std::visit(
                        [this](const auto& each) { return renewedObject(each); }, objects[object++]);
                    if (!now) {
                        if (removed)
                            removed->push_back(at);
                        continue;
                    }
                    result.objects.push_back(*std::move(now));
                }
                result.text += text[at];
            }
            if (result.text.size() == start)
                continue;
            Run run = old;
            run.end = static_cast<std::uint32_t>(result.text.size() - start);
            run.props = definitions_.renewed(old.props);
            run.link = link(old.link);
            appendRuns(result.runs, {run});
        }
        return result;
    }

    // Its pointer makes a link one link, so a copy gets a new one: beside the original it is another.
    Ref<Link> link(const Ref<Link>& old) {
        if (!old)
            return old;
        Ref<Link>& result = links_[old];
        if (!result) {
            Link copy = *old;
            definitions_.clean(copy.unknown);
            if (copy.url.empty())
                copy.anchor = bookmarks_.renamed(copy.anchor).value_or(copy.anchor);
            result = shared(std::move(copy));
        }
        return result;
    }

    std::optional<InlineObject> renewedObject(const Ref<Image>& image) {
        if (isSame_ || !image->original)
            return image;
        ++dropped_[Dropped::ImageDetails];
        Image result = *image;
        result.original = nullptr;
        return shared(std::move(result));
    }
    std::optional<InlineObject> renewedObject(const Ref<Break>& each) { return each; }
    std::optional<InlineObject> renewedObject(const Ref<NoteRef>& note) {
        const std::optional<StoryId> story =
            kind_ == StoryKind::Body ? copyOf(note->story, StoryKind::Footnote) : std::nullopt;
        if (!story) {
            ++dropped_[Dropped::Note];
            return {};
        }
        return shared(NoteRef{*story, note->customMark});
    }
    std::optional<InlineObject> renewedObject(const Ref<OpaqueInline>& old) {
        OpaqueInline result = *old;
        if (old->role == MarkerRole::None) {
            if (!isSame_) {
                ++dropped_[Dropped::OpaqueContent];
                return {};
            }
            if (old->pair == PairId{})
                return old;
            result.pair = {};
        } else {
            const std::optional<PairId> pair = pairs_.at(old->pair);
            if (!pair)
                return {};
            result.pair = *pair;
        }
        return shared(std::move(result));
    }
    std::optional<InlineObject> renewedObject(const Ref<Field>& old) {
        Field result = *old;
        definitions_.clean(result.spec.unknown);
        bookmarks_.renameIn(result.spec);
        result.props = definitions_.renewed(old->props);
        result.cached = content(old->cached.text, old->cached.runs, old->cached.objects, nullptr);
        return shared(std::move(result));
    }

    // --- Notes, comments and anchors

    // The new ID of a story, which is then copied later. Nothing if there is none of this kind.
    std::optional<StoryId> copyOf(StoryId id, StoryKind kind) {
        const Ref<Story> old = source_.stories->find(id);
        if (!old || old->kind != kind || old->blocks.empty())
            return {};
        const auto [found, isNew] = storyIds_.try_emplace(id);
        if (isNew) {
            found->second = ids_.next<StoryId>();
            waiting_.push_back({old, found->second});
        }
        return found->second;
    }

    bool addComment(const Comment& old, CommentId id, std::optional<CommentId> parent) {
        const std::optional<StoryId> story = copyOf(old.story, StoryKind::Comment);
        if (!story)
            return false;
        Comment result = old;
        result.id = id;
        result.parent = parent;
        result.story = *story;
        result.docxId = result.docxParagraphId = result.docxDurableId = {};
        definitions_.clean(result.unknown);
        comments_.push_back(std::move(result));
        return true;
    }
    // The new root of a thread that is copied with its replies.
    std::optional<CommentId> thread(CommentId root) {
        const auto [found, isNew] = threads_.try_emplace(root);
        if (!isNew)
            return found->second;
        const Comment* comment = source_.comments->find(root);
        const auto id = ids_.next<CommentId>();
        if (!comment || !addComment(*comment, id, {}))
            return {};
        found->second = id;
        if (const auto replies = replies_.find(root); replies != replies_.end())
            for (const Comment* reply : replies->second)
                if (reply->id != root && !addComment(*reply, ids_.next<CommentId>(), id))
                    ++dropped_[Dropped::Comment];
        return id;
    }

    struct Place {
        Ref<Paragraph> now;
        std::vector<std::uint32_t> removed; // the old offsets of what is gone, in order
    };
    std::optional<Position> moved(Position old) const {
        const auto found = places_.find(old.block);
        if (found == places_.end())
            return {};
        const auto& [now, removed] = found->second;
        const auto gone = std::ranges::lower_bound(removed, old.offset) - removed.begin();
        const Position result{now->id, old.offset - static_cast<std::uint32_t>(gone)};
        if (result.offset > now->text.size() || insideSurrogatePair(now->text, result.offset))
            return {};
        return result;
    }

    void drop(const AnchorRecord& old) { countDropped(old, dropped_); }

    void anchor(const AnchorRecord& old) {
        const std::optional<Position> start = moved(old.anchor.start);
        const std::optional<Position> end = moved(old.anchor.end);
        const bool isBroken = !old.payload || !start || !end;
        if (isBroken || (*start == *end && old.anchor.start != old.anchor.end)) {
            drop(old); // or nothing is left of what it was around
            return;
        }
        AnchorPayload payload = *old.payload;
        bool isChanged = definitions_.clean(payload.unknown);
        switch (old.anchor.kind) {
        case AnchorKind::Bookmark:
            if (const std::optional<std::u16string> name = bookmarks_.nameOf(old)) {
                isChanged = isChanged || *name != payload.name;
                payload.name = *name;
            } else {
                drop(old);
                return;
            }
            break;
        case AnchorKind::CommentRange: {
            const std::optional<CommentId> root =
                mayHaveComments(kind_) ? thread(payload.comment) : std::nullopt;
            if (!root) {
                drop(old);
                return;
            }
            payload.comment = *root;
            isChanged = true;
            break;
        }
        case AnchorKind::InlineWrapper:
        case AnchorKind::OpaqueRange:
            if (!isSame_ || !payload.xml) {
                drop(old);
                return;
            }
            break;
        }
        const auto id = ids_.next<AnchorId>();
        anchors_.push_back(
            {{id, old.anchor.kind, *start, *end}, isChanged ? shared(std::move(payload)) : old.payload});
    }

    const Document& source_;
    const Document& target_;
    IdSource& ids_;
    bool isSame_; // both are versions of one document
    DropReport dropped_;
    SliceDefinitions definitions_; // counts in dropped_
    PastedBookmarks bookmarks_;

    // Of the source, by what they are looked up with.
    std::unordered_map<BlockId, std::vector<std::size_t>> anchorsAt_; // by the paragraph they start in
    std::unordered_map<CommentId, std::vector<const Comment*>> replies_;

    // Of the story that is being copied.
    StoryKind kind_ = StoryKind::Body; // of the new one
    Pairs pairs_;

    std::unordered_map<BlockId, Place> places_; // of paragraphs, by their old ID
    std::vector<BlockId> order_;                // the same in reading order
    std::unordered_set<Ref<OpaqueXml>> lastShells_;
    std::unordered_map<Ref<Link>, Ref<Link>> links_;
    std::unordered_map<StoryId, StoryId> storyIds_;
    std::vector<std::pair<Ref<Story>, StoryId>> waiting_; // stories still to be copied, and their new IDs
    std::unordered_map<CommentId, std::optional<CommentId>> threads_;

    std::vector<Step> stories_;
    std::vector<Comment> comments_;
    std::vector<AnchorRecord> anchors_;
};

} // namespace

PreparedSlice renewSlice(const Document& source, const Story& body, const Document& target, Sections sections,
                         StoryKind kind, IdSource& ids, BookmarkNames& names) {
    return Renewal(source, target, ids, names).prepare(body, sections, kind);
}

} // namespace de
