#include "io/docx/range_markers.h"

#include "io/docx/comments_reader.h"
#include "io/docx/prop_element.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <memory>
#include <utility>

namespace de {

namespace {

bool endsRange(const XmlElement& marker) { return marker.localName().ends_with("End"); }

} // namespace

bool RangeMarkers::isMarker(const XmlElement& element) {
    if (element.namespaceUri() != wordUri)
        return false;
    std::string_view name = element.localName();
    if (name.ends_with("Start"))
        name.remove_suffix(5);
    else if (name.ends_with("End"))
        name.remove_suffix(3);
    else
        return false;
    return name == "bookmark" || name == "perm" || name.ends_with("Range");
}

std::optional<std::size_t> RangeMarkers::open(const XmlElement& marker, PartReading& part) {
    DocxReading& document = part.document;
    const std::string_view name = marker.localName();
    const std::string_view kind = name.substr(0, name.size() - (endsRange(marker) ? 3 : 5));
    std::string key(kind);
    key += ' ';
    key += marker.attribute(wordUri, "id").value_or("");

    std::optional<std::size_t> comment;
    if (kind == "commentRange" && document.comments != nullptr) {
        reportLeaf(marker, document, {"id", "displacedByCustomXml"});
        comment = document.comments->find(marker, document);
        if (!comment)
            return {};
    }
    if (endsRange(marker)) {
        if (const auto found = open_.lower_bound(key); found != open_.end() && found->first == key) {
            const std::size_t number = found->second;
            Range& range = ranges_[number];
            open_.erase(found);
            range.hasEnd = true;
            if (range.anchor.kind == AnchorKind::Bookmark) {
                PropElement all(marker, part, range.payload.unknown, "w:bookmarkEnd");
                all.take("id");
                all.finish();
            } else if (!comment) {
                range.payload.unknown.elements.push_back(opaqueOf(marker, part));
            }
            return number;
        }
    }
    const std::size_t number = ranges_.size();
    document.countKept(sizeof(Range));
    Range range;
    range.anchor.id = document.newAnchor();
    range.anchor.kind = AnchorKind::OpaqueRange;
    range.comment = comment;
    (endsRange(marker) ? range.hasEnd : range.hasStart) = true;
    if (!comment)
        range.payload.xml = std::make_shared<const OpaqueXml>(opaqueOf(marker, part));
    if (name == "bookmarkStart") {
        PropElement all(marker, part, range.payload.unknown);
        all.take("id");
        if (auto title = all.takeText("name")) {
            range.payload.name = std::move(*title);
            range.anchor.kind = AnchorKind::Bookmark;
            all.finish();
        }
    }
    if (comment && range.hasStart)
        commentRanges_[*comment] = number;
    ranges_.push_back(std::move(range));
    if (!endsRange(marker))
        open_.emplace(std::move(key), number); // a second start with this ID gets the second end
    return number;
}

void RangeMarkers::place(std::size_t range, bool isEnd, Position at) {
    (isEnd ? ranges_[range].anchor.end : ranges_[range].anchor.start) = at;
}

void RangeMarkers::add(const XmlElement& marker, PartReading& part, Position at) {
    if (const auto range = open(marker, part))
        place(*range, endsRange(marker), at);
}

void RangeMarkers::addBetween(const XmlElement& marker, PartReading& part) {
    if (const auto range = open(marker, part))
        waiting_.push_back({*range, endsRange(marker)});
}

void RangeMarkers::addReference(std::size_t comment, Position at) {
    references_.emplace(comment, at);
    const auto found = commentRanges_.find(comment);
    if (found != commentRanges_.end() && !ranges_[found->second].hasEnd) {
        ranges_[found->second].anchor.end = at;
        ranges_[found->second].isMentioned = true;
    }
}

void RangeMarkers::startParagraph(BlockId paragraph) {
    for (const Waiting& each : waiting_)
        place(each.range, each.isEnd, {paragraph, 0});
    waiting_.clear();
}

void RangeMarkers::finishComment(const Range& range, std::size_t comment, DocxReading& document) {
    Anchor anchor = range.anchor;
    anchor.kind = AnchorKind::CommentRange;
    // A range that lost its end goes to the reference, which Word puts behind the end.
    if (!range.hasEnd && !range.isMentioned)
        anchor.end = anchor.start;
    document.comments->place(comment, anchor, document);
}

void RangeMarkers::finish(Position end, DocxReading& document) {
    for (const Waiting& each : waiting_)
        place(each.range, each.isEnd, end);
    for (Range& range : ranges_) {
        if (!range.hasStart)
            range.anchor.start = range.anchor.end;
        if (const auto comment = range.comment) {
            finishComment(range, *comment, document);
            continue;
        }
        if (!range.hasEnd)
            range.anchor.end = range.anchor.start;
        if (range.anchor.kind == AnchorKind::Bookmark && !range.hasEnd) {
            range.anchor.kind = AnchorKind::OpaqueRange;
            AnchorPayload opaque;
            opaque.xml = std::move(range.payload.xml);
            range.payload = std::move(opaque);
        } else if (range.anchor.kind == AnchorKind::Bookmark) {
            range.payload.xml = nullptr;
        }
        document.anchors.push_back(
            {range.anchor, std::make_shared<const AnchorPayload>(std::move(range.payload))});
    }
    for (const auto& [comment, at] : references_)
        if (!document.comments->isPlaced(comment))
            document.comments->place(comment, {document.newAnchor(), AnchorKind::CommentRange, at, at},
                                     document);
}

} // namespace de
