#include "core/model/document.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <iterator>
#include <utility>

namespace de {

namespace {

StoryId storyId(const Ref<Story>& story) { return story ? story->id : StoryId{}; }

} // namespace

DocumentId newDocumentId() {
    static std::atomic<std::uint64_t> last{0};
    return {++last};
}

StoryMap::StoryMap(std::vector<Ref<Story>> stories) {
    if (!std::ranges::is_sorted(stories, {}, storyId)) // for a change in one of thousands of notes
        std::ranges::stable_sort(stories, {}, storyId);
    const auto found = std::ranges::find_if(
        stories, [](const Ref<Story>& story) { return story && story->kind == StoryKind::Body; });
    if (found != stories.end()) {
        body_ = *found;
        bodyIndex_ = static_cast<std::size_t>(found - stories.begin());
        stories.erase(found);
    }
    rest_ = std::make_shared<const std::vector<Ref<Story>>>(std::move(stories));
}

Ref<Story> StoryMap::find(StoryId id) const {
    if (body_ && body_->id == id)
        return body_;
    const auto found = std::ranges::lower_bound(*rest_, id, {}, storyId);
    return found != rest_->end() && storyId(*found) == id ? *found : nullptr;
}

StoryMap StoryMap::with(StoryId id, const Ref<Story>& story) const {
    if (body_ && body_->id == id && story && story->id == id && story->kind == StoryKind::Body) {
        StoryMap result = *this;
        result.body_ = story;
        return result;
    }
    std::vector<Ref<Story>> stories;
    stories.reserve(size() + 1);
    std::ranges::copy_if(*this, std::back_inserter(stories),
                         [id](const Ref<Story>& each) { return storyId(each) != id; });
    if (story)
        stories.insert(std::ranges::upper_bound(stories, story->id, {}, storyId), story);
    return StoryMap(std::move(stories));
}

bool StoryMap::differsOnlyInBody(const StoryMap& other) const {
    return rest_ == other.rest_ && body_ && other.body_ && body_->id == other.body_->id;
}

CommentTable::CommentTable(std::vector<Comment> comments) : comments_(std::move(comments)) {
    std::ranges::stable_sort(comments_, {}, &Comment::id);
}

const Comment* CommentTable::find(CommentId id) const {
    const auto found = std::ranges::lower_bound(comments_, id, {}, &Comment::id);
    return found != comments_.end() && found->id == id ? &*found : nullptr;
}

AnchorTable::AnchorTable(std::vector<AnchorRecord> records) {
    std::ranges::stable_sort(records, {}, [](const AnchorRecord& record) { return record.anchor.id; });
    Payloads payloads;
    anchors_.reserve(records.size());
    payloads.reserve(records.size());
    for (AnchorRecord& record : records) {
        anchors_.push_back(record.anchor);
        payloads.push_back(std::move(record.payload));
    }
    payloads_ = std::make_shared<const Payloads>(std::move(payloads));
}

AnchorTable::AnchorTable(const AnchorTable& old, std::vector<Anchor> moved)
    : anchors_(std::move(moved)), payloads_(old.payloads_) {
    assert(std::ranges::equal(anchors_, old.anchors_, {}, &Anchor::id, &Anchor::id));
}

AnchorRecord AnchorTable::at(std::size_t index) const {
    assert(index < size());
    return {anchors_[index], (*payloads_)[index]};
}

std::optional<AnchorRecord> AnchorTable::find(AnchorId id) const {
    const auto found = std::ranges::lower_bound(anchors_, id, {}, &Anchor::id);
    if (found == anchors_.end() || found->id != id)
        return std::nullopt;
    return at(static_cast<std::size_t>(found - anchors_.begin()));
}

const NumberingInstance* Numbering::findInstance(NumId id) const {
    const auto found = std::ranges::find(instances, id, &NumberingInstance::id);
    return found != instances.end() ? &*found : nullptr;
}

const AbstractNumbering* Numbering::findAbstract(AbstractNumId id) const {
    const auto found = std::ranges::find(abstracts, id, &AbstractNumbering::id);
    return found != abstracts.end() ? &*found : nullptr;
}

Ref<Style> StyleSheet::find(std::string_view id) const {
    const auto found =
        std::ranges::find_if(styles, [id](const Ref<Style>& style) { return style && style->id == id; });
    return found != styles.end() ? *found : nullptr;
}

} // namespace de
