#include "core/model/document.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <utility>

namespace de {

namespace {

StoryId storyId(const Ref<Story>& story) { return story ? story->id : StoryId{}; }

} // namespace

DocumentId newDocumentId() {
    static std::atomic<std::uint64_t> last{0};
    return {++last};
}

StoryMap::StoryMap(std::vector<Ref<Story>> stories) : stories_(std::move(stories)) {
    std::ranges::stable_sort(stories_, {}, storyId);
}

Ref<Story> StoryMap::find(StoryId id) const {
    const auto found = std::ranges::lower_bound(stories_, id, {}, storyId);
    return found != stories_.end() && storyId(*found) == id ? *found : nullptr;
}

Ref<Story> StoryMap::body() const {
    const auto found = std::ranges::find_if(
        stories_, [](const auto& story) { return story && story->kind == StoryKind::Body; });
    return found != stories_.end() ? *found : nullptr;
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
