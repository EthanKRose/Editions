#include "io/docx/story_reader.h"

#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <memory>
#include <string>
#include <utility>
#include <variant>

namespace de {

namespace {

// Whether a list of blocks may end with this one. A wrapper ends with a paragraph itself.
bool canBeLast(const Block& block) {
    return !std::holds_alternative<Ref<Table>>(block) && !std::holds_alternative<Ref<OpaqueBlock>>(block);
}

} // namespace

BlockList StoryReader::read(const XmlElement& story) {
    if (kind_ == StoryKind::Body || kind_ == StoryKind::Header || kind_ == StoryKind::Footer)
        reportAttributes(story, document_);
    std::vector<XmlElement> elements = childrenOf(story);
    if (kind_ == StoryKind::Body && !elements.empty() && elements.back().is(wordUri, "sectPr"))
        elements.pop_back();
    plans_ = planFields(story, kind_ == StoryKind::Body, document_);
    BlockList result(readBlocks(elements, {0, kind_ == StoryKind::Body}, story));
    markers_.finish({paragraph_, lastSize_}, document_);
    return result;
}

std::vector<Block> StoryReader::readBlocks(const std::vector<XmlElement>& elements, Place place,
                                           const XmlElement& owner) {
    std::vector<Block> blocks;
    for (std::size_t i = 0; i < elements.size(); ++i) {
        const XmlElement& element = elements[i];
        document_.checkStop();
        if (const auto contents = plans_.blocks.extract(element.id())) {
            const auto start = elements.begin() + static_cast<std::ptrdiff_t>(i);
            const auto last =
                std::ranges::find(start, elements.end(), contents.mapped().last, &XmlElement::id);
            const std::vector<XmlElement> inside(start, last + 1); // it is there: see FieldPlans
            blocks.push_back(readFieldBlock(inside, plans_.fields[contents.mapped().field], place, owner));
            i += inside.size() - 1;
        } else if (element.is(wordUri, "p"))
            blocks.emplace_back(readParagraph(element, place));
        else if (element.is(wordUri, "tbl"))
            blocks.push_back(readTable(element, place));
        else if (isWrapper(element, false))
            blocks.push_back(readWrapper(element, place));
        else if (isMarker(element))
            readMarker(element, true);
        else if (!isPassing(element))
            blocks.push_back(opaqueBlock(element));
    }
    if (blocks.empty() || !canBeLast(blocks.back())) {
        document_.add(LossSeverity::Approximated, LossCode::Repaired, owner.name());
        blocks.emplace_back(emptyParagraph());
    }
    return blocks;
}

Block StoryReader::readWrapper(const XmlElement& element, Place place) {
    checkDepth(place.depth + 1);
    Wrapper result;
    result.id = document_.newBlock();
    const WrapperParts parts = partsOf(element);
    result.children = BlockList(readBlocks(parts.children, {place.depth + 1, place.maySectionEnd}, element));
    result.shell = std::make_shared<const OpaqueXml>(shellOf(element, parts.holder, parts.children, part_));
    return std::make_shared<const Wrapper>(std::move(result));
}

Block StoryReader::opaqueBlock(const XmlElement& element) {
    OpaqueBlock result;
    result.id = document_.newBlock();
    result.xml = std::make_shared<const OpaqueXml>(opaqueOf(element, part_));
    document_.add(LossSeverity::Preserved, LossCode::UnknownElement, element.name(), Position{result.id, 0});
    return std::make_shared<const OpaqueBlock>(std::move(result));
}

Ref<Paragraph> StoryReader::emptyParagraph() {
    Paragraph result;
    result.id = paragraph_ = document_.newBlock();
    lastSize_ = 0;
    markers_.startParagraph(paragraph_);
    return std::make_shared<const Paragraph>(std::move(result));
}

void StoryReader::checkDepth(std::size_t depth) const {
    const std::size_t most = document_.limits.document.blockNesting;
    if (depth > most)
        document_.refuse("nesting of tables and content controls", most);
}

bool StoryReader::isMarker(const XmlElement& element) {
    return MoveRanges::isMarker(element) || RangeMarkers::isMarker(element);
}

void StoryReader::readMarker(const XmlElement& marker, bool isBetween) {
    if (MoveRanges::isMarker(marker))
        moves_.add(marker, part_);
    else if (isBetween)
        markers_.addBetween(marker, part_);
    else
        markers_.add(marker, part_, placeOf(marker));
}

// Nothing can start or end in the result of a Field, so the range is made to have the field in it.
Position StoryReader::placeOf(const XmlElement& marker) {
    Position result = here();
    if (isInField()) {
        document_.add(LossSeverity::Approximated, LossCode::Repaired, marker.name());
        if (marker.localName().ends_with("End"))
            ++result.offset;
    }
    return result;
}

std::optional<StoryId> readHeader(PartReading& main, std::string_view relationship, StoryKind kind) {
    DocxReading& document = main.document;
    const Relationship* const found = main.find(relationship);
    const Part* const part = found != nullptr ? main.target(*found) : nullptr;
    if (part == nullptr) {
        document.add(LossSeverity::Lost, LossCode::MissingTarget,
                     std::string(kind == StoryKind::Header ? "w:headerReference " : "w:footerReference ") +
                         std::string(relationship));
        return {};
    }
    const std::string& name = part->entry.name;
    const auto [known, isNew] = document.headers.try_emplace({name, kind});
    if (!isNew)
        return known->second;
    // The other kind, if that has it, is the one whose part this is.
    const StoryKind other = kind == StoryKind::Header ? StoryKind::Footer : StoryKind::Header;
    const bool isOther = document.headers.contains({name, other});
    if (const auto xml = document.xmlOf(*part, wordUri, {"hdr", "ftr"})) {
        PartReading inside(document, *part);
        const StoryId id = document.newStory();
        document.stories.push_back(std::make_shared<const Story>(
            Story{id, kind, StoryReader(inside, kind).read(xml->root()), isOther ? "" : name}));
        known->second = id;
    }
    return known->second;
}

} // namespace de
