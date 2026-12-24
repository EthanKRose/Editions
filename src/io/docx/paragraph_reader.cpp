#include "io/docx/drawing_reader.h"
#include "io/docx/property_rules.h"
#include "io/docx/story_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace de {

namespace {

// The text of w:t. Spaces at its ends count only if it says so, and an end of a line is a space.
std::u16string textOf(const XmlElement& element) {
    constexpr std::string_view spaces = " \t\r\n";
    std::string text = element.text();
    if (element.attribute("http://www.w3.org/XML/1998/namespace", "space") != "preserve") {
        text.erase(0, std::min(text.find_first_not_of(spaces), text.size()));
        text.erase(text.find_last_not_of(spaces) + 1);
    }
    std::ranges::replace_if(text, [](char c) { return c == '\r' || c == '\n'; }, ' ');
    return legalUtf16(text);
}

// The character that an empty element such as w:tab stands for, or 0.
char16_t characterOf(const XmlElement& element) {
    if (element.namespaceUri() != wordUri)
        return 0;
    const std::string_view name = element.localName();
    return name == "tab"             ? u'\t'
           : name == "cr"            ? u'\n'
           : name == "noBreakHyphen" ? u'\u2011'
           : name == "softHyphen"    ? u'\u00AD'
                                     : u'\0';
}

} // namespace

Ref<Paragraph> StoryReader::readParagraph(const XmlElement& element, Place place) {
    Paragraph result;
    result.id = paragraph_ = document_.newBlock();
    markers_.startParagraph(paragraph_);
    reportAttributes(element, document_);
    ParagraphLook look = readLook(element.child(wordUri, "pPr"), place);
    result.props = std::move(look.props);
    result.mark.props = std::move(look.mark);
    result.mark.sectionBreak = std::move(look.section);

    bool isFirst = true;
    for (XmlElement child = element.firstChild(); child; child = child.next()) {
        const bool isLook = child.is(wordUri, "pPr");
        if (isLook && !std::exchange(isFirst, false))
            document_.add(LossSeverity::Approximated, LossCode::Repeated, child.name());
        if (!isLook)
            readInline(child, 0);
    }
    lastSize_ = content_.size();
    InlineSlice content = std::exchange(content_, {}).take();
    result.text = std::move(content.text);
    result.runs = std::move(content.runs);
    result.objects = std::move(content.objects);
    return std::make_shared<const Paragraph>(std::move(result));
}

ParagraphLook StoryReader::readLook(const XmlElement& element, Place place) {
    if (!element)
        return {};
    // Where no section can end, w:sectPr is kept without a meaning.
    const XmlElement section = place.maySectionEnd ? element.child(wordUri, "sectPr") : XmlElement();
    if (section) {
        ParagraphLook look = readLookOf(element, {"rPr", "sectPr"});
        look.section = readSectionProps(section, part_);
        return look;
    }
    std::string xml = element.xml();
    const auto known = part_.paragraphs.find(xml);
    if (known != part_.paragraphs.end())
        return known->second;
    const std::size_t before = document_.reported;
    ParagraphLook look = readLookOf(element, {"rPr"});
    if (document_.reported == before)
        part_.paragraphs.emplace(std::move(xml), look);
    return look;
}

ParagraphLook StoryReader::readLookOf(const XmlElement& element,
                                      std::initializer_list<std::string_view> others) {
    ParagraphProps props;
    PropElement all(element, part_, props.unknown);
    all.children(paragraphRules(), props, others);
    all.finish();
    ParagraphLook look;
    look.props = std::make_shared<const ParagraphProps>(std::move(props));
    look.mark = readRunProps(element.child(wordUri, "rPr"), part_);
    return look;
}

void StoryReader::readInline(const XmlElement& element, std::size_t depth) {
    if (element.is(wordUri, "r"))
        readRun(element);
    else if (isWrapper(element, true))
        readInlineWrapper(element, depth);
    else if (RangeMarkers::isMarker(element))
        markers_.add(element, part_, here());
    else if (!isPassing(element))
        addOpaque(element, emptyOf<RunProps>());
}

// The outer one of two around the same text has the smaller ID.
void StoryReader::readInlineWrapper(const XmlElement& element, std::size_t depth) {
    checkDepth(depth + 1);
    Anchor anchor{document_.newAnchor(), AnchorKind::InlineWrapper, here(), {}};
    const WrapperParts parts = partsOf(element);
    for (const XmlElement& child : parts.children)
        readInline(child, depth + 1);
    anchor.end = here();
    AnchorPayload payload;
    payload.xml = std::make_shared<const OpaqueXml>(shellOf(element, parts.holder, parts.children, part_));
    document_.anchors.push_back({anchor, std::make_shared<const AnchorPayload>(std::move(payload))});
}

void StoryReader::readRun(const XmlElement& element) {
    reportAttributes(element, document_);
    const Ref<RunProps> props = readRunProps(element.child(wordUri, "rPr"), part_);
    bool isFirst = true;
    for (XmlElement child = element.firstChild(); child; child = child.next()) {
        if (child.is(wordUri, "rPr")) {
            if (!std::exchange(isFirst, false))
                document_.add(LossSeverity::Approximated, LossCode::Repeated, child.name());
        } else if (child.is(wordUri, "t")) {
            reportLeaf(child, document_);
            content_.add(textOf(child), props);
        } else if (const char16_t character = characterOf(child); character != 0) {
            reportLeaf(child, document_);
            content_.add(std::u16string_view(&character, 1), props);
        } else if (child.is(wordUri, "br")) {
            readBreak(child, props);
        } else if (const Ref<Image> image =
                       child.is(wordUri, "drawing") ? readPicture(child, part_) : nullptr) {
            content_.add(image, props);
        } else if (!isPassing(child)) {
            addOpaque(child, props);
        }
    }
}

void StoryReader::readBreak(const XmlElement& element, const Ref<RunProps>& props) {
    const std::string_view type = element.attribute(wordUri, "type").value_or("textWrapping");
    reportLeaf(element, document_, {"type", "clear"});
    if (type == "page" || type == "column") {
        Break object;
        object.kind = type == "page" ? BreakKind::Page : BreakKind::Column;
        content_.add(std::make_shared<const Break>(object), props);
        return;
    }
    // Where the text goes on beside a picture, or another kind that we do not know: an ordinary line break.
    const auto clear = element.attribute(wordUri, "clear");
    if (type != "textWrapping" || (clear && *clear != "none"))
        document_.add(LossSeverity::Lost, LossCode::UnsupportedValue,
                      std::string(element.name()) + " " + std::string(clear.value_or(type)));
    content_.add(u"\n", props);
}

void StoryReader::addOpaque(const XmlElement& element, const Ref<RunProps>& props) {
    OpaqueInline object;
    object.xml = std::make_shared<const OpaqueXml>(opaqueOf(element, part_));
    document_.add(LossSeverity::Preserved, LossCode::UnknownElement, element.name(), here());
    content_.add(std::make_shared<const OpaqueInline>(std::move(object)), props);
}

} // namespace de
