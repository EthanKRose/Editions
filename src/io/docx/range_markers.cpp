#include "io/docx/range_markers.h"

#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <memory>
#include <string_view>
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

std::size_t RangeMarkers::open(const XmlElement& marker, PartReading& part) {
    const std::string_view name = marker.localName();
    std::string key(name.substr(0, name.size() - (endsRange(marker) ? 3 : 5)));
    key += ' ';
    key += marker.attribute(wordUri, "id").value_or("");
    if (endsRange(marker)) {
        if (const auto found = open_.find(key); found != open_.end()) {
            const std::size_t range = found->second;
            open_.erase(found);
            payloads_[range].unknown.elements.push_back(opaqueOf(marker, part));
            hasEnd_[range] = true;
            return range;
        }
    }
    const std::size_t range = ranges_.size();
    ranges_.push_back({part.document.newAnchor(), AnchorKind::OpaqueRange, {}, {}});
    AnchorPayload payload;
    payload.xml = std::make_shared<const OpaqueXml>(opaqueOf(marker, part));
    payloads_.push_back(std::move(payload));
    hasEnd_.push_back(false);
    if (!endsRange(marker))
        open_.emplace(std::move(key), range); // a second start with this ID has no end of its own
    return range;
}

void RangeMarkers::place(std::size_t range, bool isEnd, Position at) {
    (isEnd ? ranges_[range].end : ranges_[range].start) = at;
}

void RangeMarkers::add(const XmlElement& marker, PartReading& part, Position at) {
    const std::size_t range = open(marker, part);
    place(range, hasEnd_[range], at);
}

void RangeMarkers::addBetween(const XmlElement& marker, PartReading& part) {
    const std::size_t range = open(marker, part);
    waiting_.push_back({range, hasEnd_[range]});
}

void RangeMarkers::startParagraph(BlockId paragraph) {
    for (const Waiting& each : waiting_)
        place(each.range, each.isEnd, {paragraph, 0});
    waiting_.clear();
}

void RangeMarkers::finish(Position end, DocxReading& document) {
    for (const Waiting& each : waiting_)
        place(each.range, each.isEnd, end);
    for (std::size_t i = 0; i < ranges_.size(); ++i) {
        if (!hasEnd_[i])
            ranges_[i].end = ranges_[i].start;
        document.anchors.push_back(
            {ranges_[i], std::make_shared<const AnchorPayload>(std::move(payloads_[i]))});
    }
}

} // namespace de
