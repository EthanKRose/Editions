#include "io/docx/revision_reader.h"

#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

namespace de {

bool isChange(const XmlElement& element) {
    const std::string_view name = element.localName();
    return element.namespaceUri() == wordUri &&
           (name == "ins" || name == "del" || name == "moveFrom" || name == "moveTo");
}

Ref<RevisionInfo> readRevision(const XmlElement& element, PartReading& part) {
    RevisionInfo info;
    PropElement all(element, part, info.unknown);
    all.leaveChildren();
    all.take("id");
    info.author = all.takeText("author").value_or(u"");
    info.dateText = takeDate(all);
    all.finish();
    std::string key = legalUtf8(element.attribute(wordUri, "author").value_or("")) + '\n' + info.dateText;
    for (const UnknownAttribute& each : info.unknown.attributes)
        key.append("\n")
            .append(each.namespaceUri)
            .append(" ")
            .append(each.name)
            .append("=")
            .append(each.value);
    Ref<RevisionInfo>& known = part.document.revisions[key];
    if (!known) {
        // The text is there twice, in UTF-8 and in UTF-16.
        part.document.countKept(sizeof(RevisionInfo) + key.size() + 2 * info.author.size() +
                                info.dateText.size());
        known = std::make_shared<const RevisionInfo>(std::move(info));
    }
    return known;
}

Ref<RevisionInfo> readRevisionLeaf(const XmlElement& element, PartReading& part, std::string_view allowed) {
    bool isFirst = true;
    for (XmlElement child = element.firstChild(); child; child = child.next())
        if (!child.is(wordUri, allowed) || !std::exchange(isFirst, false))
            part.document.add(LossSeverity::Lost, LossCode::UnknownElement, child.name());
    return readRevision(element, part);
}

bool MoveRanges::isMarker(const XmlElement& element) {
    const std::string_view name = element.localName();
    return element.namespaceUri() == wordUri && (name == "moveFromRangeStart" || name == "moveFromRangeEnd" ||
                                                 name == "moveToRangeStart" || name == "moveToRangeEnd");
}

void MoveRanges::add(const XmlElement& marker, PartReading& part) {
    const std::size_t side = marker.localName().starts_with("moveFrom") ? 1 : 0;
    Half& half = halves_.at(side);
    std::string id(marker.attribute(wordUri, "id").value_or(""));
    if (marker.localName().ends_with("End")) {
        reportLeaf(marker, part.document, {"id", "displacedByCustomXml"});
        if (const auto found = half.byId.find(id); found != half.byId.end()) {
            const auto range = half.open.find(found->second);
            closed_.at(side) = range->second;
            half.open.erase(range);
            half.byId.erase(found);
        }
        return;
    }
    // The author and the time are said again by what was moved.
    reportLeaf(marker, part.document,
               {"id", "name", "author", "date", "colFirst", "colLast", "displacedByCustomXml"});
    DocxReading& document = part.document;
    const auto name = marker.attribute(wordUri, "name");
    MoveId unnamed;
    MoveId& move = name ? document.moves[std::string(*name)] : unnamed;
    if (move == MoveId{})
        move = {++document.lastMove.value};
    if (half.byId.emplace(std::move(id), half.last + 1).second)
        half.open.emplace(++half.last, move);
}

std::optional<MoveId> MoveRanges::current(bool isFrom) const {
    const auto& open = halves_.at(isFrom ? 1 : 0).open;
    return open.empty() ? std::nullopt : std::optional(open.rbegin()->second);
}

std::optional<MoveId> MoveRanges::atParagraphEnd(bool isFrom) const {
    const auto open = current(isFrom);
    return open ? open : closed_.at(isFrom ? 1 : 0);
}

} // namespace de
