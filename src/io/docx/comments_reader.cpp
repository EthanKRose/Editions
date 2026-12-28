#include "io/docx/comments_reader.h"

#include "io/docx/prop_element.h"
#include "io/docx/property_readers.h"
#include "io/docx/story_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <memory>
#include <utility>

namespace de {

namespace {

// The paragraph whose ID stands for the comment: the last one, also if it is in a content control.
XmlElement lastParagraphIn(const XmlElement& holder) {
    XmlElement last;
    for (XmlElement each = holder.firstChild(); each; each = each.next()) {
        if (each.is(wordUri, "p"))
            last = each;
        else if (const XmlElement content = each.is(wordUri, "sdt") ? partsOf(each).holder : XmlElement())
            if (const XmlElement inside = lastParagraphIn(content))
                last = inside;
    }
    return last;
}

// The children with this name. Others are reported.
std::vector<XmlElement> childrenOf(const XmlElement& root, std::string_view uri, std::string_view name,
                                   DocxReading& document) {
    std::vector<XmlElement> result;
    reportAttributes(root, document);
    for (const XmlElement& child : childrenOf(root))
        if (child.is(uri, name))
            result.push_back(child);
        else if (!isPassing(child))
            document.add(LossSeverity::Lost, LossCode::UnknownElement, child.name());
    return result;
}

// The parts beside the comments have none that we know.
void leaveChildren(PropElement& element, DocxReading& document) {
    for (const XmlElement& child : childrenOf(element.element()))
        document.add(LossSeverity::Lost, LossCode::UnknownElement, child.name());
    element.leaveChildren();
}

} // namespace

CommentsReader::CommentsReader(std::unique_ptr<OpenPart> part, DocxReading& document)
    : document_(document), part_(std::move(part)) {
    if (!part_)
        return;
    for (const XmlElement& child : childrenOf(part_->xml.root(), wordUri, "comment", document)) {
        Entry entry;
        Comment& comment = entry.comment;
        entry.element = child;
        comment.docxId = legalUtf8(child.attribute(wordUri, "id").value_or(""));
        if (!byId_.emplace(comment.docxId, entries_.size()).second) {
            document.add(LossSeverity::Approximated, LossCode::Repeated,
                         std::string(child.name()) + " " + comment.docxId);
            continue;
        }
        PropElement all(child, part_->reading, comment.unknown);
        all.leaveChildren();
        all.take("id");
        comment.author = all.takeText("author").value_or(u"");
        comment.initials = all.takeText("initials").value_or(u"");
        comment.dateText = takeDate(all);
        all.finish();
        if (const XmlElement last = lastParagraphIn(child))
            comment.docxParagraphId = legalUtf8(last.attribute(word2010Uri, "paraId").value_or(""));
        if (!comment.docxParagraphId.empty())
            byParagraph_.emplace(comment.docxParagraphId, entries_.size());
        comment.id = {entries_.size() + 1};
        comment.story = document.newStory();
        entries_.push_back(std::move(entry));
    }
}

CommentsReader::Entry* CommentsReader::named(const XmlElement& mention, const Index& index,
                                             std::string_view uri, std::string_view name) {
    const std::string id(mention.attribute(uri, name).value_or(""));
    const auto found = index.find(id);
    if (found != index.end())
        return &entries_[found->second];
    document_.add(LossSeverity::Lost, LossCode::MissingTarget, std::string(mention.name()) + " " + id);
    return nullptr;
}

void CommentsReader::readExtended(const XmlElement& root, PartReading& part) {
    for (const XmlElement& child : childrenOf(root, word2012Uri, "commentEx", document_)) {
        Entry* const entry = named(child, byParagraph_, word2012Uri, "paraId");
        if (entry == nullptr)
            continue;
        PropElement all(child, part, entry->comment.unknown, "w15:commentEx");
        leaveChildren(all, document_);
        all.take("paraId", word2012Uri);
        if (const auto done = flagOf(all.peek("done", word2012Uri).value_or(""))) {
            entry->comment.resolved = *done;
            all.take("done", word2012Uri);
        }
        if (const auto parent = all.take("paraIdParent", word2012Uri)) {
            const auto found = byParagraph_.find(std::string(*parent));
            if (found != byParagraph_.end())
                entry->answered = found->second;
            else
                document_.add(LossSeverity::Approximated, LossCode::MissingTarget,
                              std::string(child.name()) + " " + std::string(*parent));
        }
        all.finish();
    }
}

void CommentsReader::readIds(const XmlElement& root, PartReading& part) {
    for (const XmlElement& child : childrenOf(root, commentIdsUri, "commentId", document_)) {
        Entry* const entry = named(child, byParagraph_, commentIdsUri, "paraId");
        if (entry == nullptr)
            continue;
        PropElement all(child, part, entry->comment.unknown, "w16cid:commentId");
        leaveChildren(all, document_);
        all.take("paraId", commentIdsUri);
        entry->comment.docxDurableId = legalUtf8(all.take("durableId", commentIdsUri).value_or(""));
        all.finish();
        byDurableId_.emplace(entry->comment.docxDurableId, static_cast<std::size_t>(entry - entries_.data()));
    }
}

void CommentsReader::readExtensible(const XmlElement& root, PartReading& part) {
    for (const XmlElement& child : childrenOf(root, commentsExtensibleUri, "commentExtensible", document_)) {
        Entry* const entry = named(child, byDurableId_, commentsExtensibleUri, "durableId");
        if (entry == nullptr)
            continue;
        Comment& comment = entry->comment;
        PropElement all(child, part, comment.unknown, "w16cex:commentExtensible");
        leaveChildren(all, document_);
        all.take("durableId", commentsExtensibleUri);
        if (const auto utc = all.take("dateUtc", commentsExtensibleUri)) {
            comment.dateText = legalUtf8(*utc);
        }
        all.finish();
    }
}

std::size_t CommentsReader::rootOf(std::size_t comment) {
    // Each comment on the way then answers the root itself, so all of them together take one pass.
    std::vector<std::size_t> way;
    std::size_t root = comment;
    while (entries_[root].answered != none) {
        way.push_back(root);
        const std::size_t next =
            std::exchange(entries_[root].answered, none); // so that a circle ends where it was entered
        root = next;
    }
    for (const std::size_t each : way)
        if (each != root)
            entries_[each].answered = root;
    return root;
}

void CommentsReader::joinThreads() {
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const std::size_t before = entries_[i].answered;
        const std::size_t root = rootOf(i);
        if (before != entries_[i].answered)
            document_.add(LossSeverity::Approximated, LossCode::Repaired, "w15:commentEx");
        if (root != i)
            entries_[i].comment.parent = entries_[root].comment.id;
    }
    for (Entry& each : entries_)
        if (each.comment.parent)
            each.comment.resolved = false; // that is said of the whole thread
}

std::optional<std::size_t> CommentsReader::find(const XmlElement& mention, DocxReading& document) const {
    const std::string id(mention.attribute(wordUri, "id").value_or(""));
    const auto found = byId_.find(id);
    if (found != byId_.end())
        return found->second;
    document.add(LossSeverity::Approximated, LossCode::MissingTarget, std::string(mention.name()) + " " + id);
    return {};
}

void CommentsReader::place(std::size_t comment, const Anchor& range, DocxReading& document) {
    Entry& entry = entries_[comment];
    if (entry.comment.parent)
        return;
    if (std::exchange(entry.isPlaced, true)) {
        document.add(LossSeverity::Approximated, LossCode::Repeated,
                     "w:commentRangeStart " + entry.comment.docxId);
        return;
    }
    AnchorPayload payload;
    payload.comment = entry.comment.id;
    document.anchors.push_back({range, std::make_shared<const AnchorPayload>(std::move(payload))});
}

CommentTable CommentsReader::readStories() {
    std::vector<Comment> comments;
    for (Entry& entry : entries_) {
        Comment& comment = entry.comment;
        if (!comment.parent && !entry.isPlaced) {
            document_.add(LossSeverity::Preserved, LossCode::NotShown, "w:comment " + comment.docxId);
            comment.hadNoPlace = !document_.keptComments.contains(comment.docxId);
        }
        document_.stories.push_back(std::make_shared<const Story>(
            Story{comment.story, StoryKind::Comment,
                  StoryReader(part_->reading, StoryKind::Comment).read(entry.element), comment.docxId}));
        comments.push_back(comment);
    }
    return CommentTable(std::move(comments));
}

} // namespace de
