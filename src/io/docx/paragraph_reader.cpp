#include "core/text/legal_text.h"
#include "io/docx/comments_reader.h"
#include "io/docx/drawing_reader.h"
#include "io/docx/field_code.h"
#include "io/docx/notes_reader.h"
#include "io/docx/property_rules.h"
#include "io/docx/revision_reader.h"
#include "io/docx/story_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <charconv>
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

// The character that a w:sym names, or 0 if it is none that text can have.
char16_t signOf(std::string_view code) {
    unsigned value = 0;
    const char* const start = code.data();
    const char* const end = start + code.size();
    const auto [stop, problem] = std::from_chars(start, end, value, 16);
    const auto sign = static_cast<char16_t>(value);
    const bool isSign = !code.empty() && code.size() <= 4 && problem == std::errc() && stop == end &&
                        value >= 0x20 && legalText({&sign, 1}).front() == sign;
    return isSign ? sign : u'\0';
}

} // namespace

Ref<Paragraph> StoryReader::readParagraph(const XmlElement& element, Place place) {
    Paragraph result;
    result.id = paragraph_ = document_.newBlock();
    if (firstParagraph_ == BlockId{})
        firstParagraph_ = paragraph_;
    markers_.startParagraph(paragraph_);
    moves_.startParagraph();
    reportAttributes(element, document_);
    ParagraphLook look = readLook(element.child(wordUri, "pPr"), place);
    result.props = std::move(look.props);
    result.propsChange = std::move(look.change);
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
    result.mark.marks = readParagraphEnd(element);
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
        ParagraphLook look = readLookOf(element, {"rPr", "pPrChange", "sectPr"});
        look.section = readSectionProps(section, part_);
        return look;
    }
    std::string xml = element.xml();
    const auto known = part_.paragraphs.find(xml);
    if (known != part_.paragraphs.end())
        return known->second;
    const std::size_t before = document_.reported;
    ParagraphLook look = readLookOf(element, {"rPr", "pPrChange"});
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
    look.change = readChange(element, "pPrChange", part_, paragraphRules());
    look.mark = readProps(element.child(wordUri, "rPr"), part_, runRules(),
                          {"ins", "del", "moveFrom", "moveTo", "rPrChange"});
    return look;
}

void StoryReader::readInline(const XmlElement& element, std::size_t depth) {
    if (element.is(wordUri, "r"))
        readRun(element);
    else if (isChange(element))
        readChanged(element, depth);
    else if (element.is(wordUri, "hyperlink"))
        readLink(element, depth);
    else if (element.is(wordUri, "fldSimple") && loose_ == nullptr)
        readSimpleField(element, depth);
    else if (isWrapper(element, true) && !element.is(wordUri, "fldSimple"))
        readInlineWrapper(element, depth);
    else if (isMarker(element))
        readMarker(element, false);
    else if (!isPassing(element))
        addOpaque(element, lookOf({}), false);
}

Run StoryReader::lookOf(const RunLook& own) const {
    Run result;
    result.props = own.props;
    result.link = link_;
    RevisionMarks marks{{}, {}, own.change};
    if (!isInField()) { // the field as a whole has the marks of what is in it
        marks.inserted = inserted_;
        marks.deleted = deleted_;
    }
    if (marks.inserted || marks.deleted || marks.formatted) {
        document_.countInline();
        result.marks = std::make_shared<const RevisionMarks>(std::move(marks));
    }
    return result;
}

void StoryReader::readLink(const XmlElement& element, std::size_t depth) {
    checkDepth(depth + 1);
    Link link;
    PropElement all(element, part_, link.unknown);
    all.leaveChildren();
    if (const auto id = all.take("id", relationshipUri)) {
        const Relationship* const target = part_.find(*id);
        if (target != nullptr && target->external) {
            document_.countKept(2 * target->target.size());
            link.url = legalUtf16(target->target);
        } else {
            document_.add(LossSeverity::Lost, LossCode::MissingTarget,
                          std::string(element.name()) + " " + std::string(*id));
        }
    }
    link.anchor = all.takeText("anchor").value_or(u"");
    enterDocument(link);
    link.tooltip = all.takeText("tooltip").value_or(u"");
    all.finish();
    const Ref<Link> outer = std::exchange(link_, std::make_shared<const Link>(std::move(link)));
    const std::uint32_t before = content_.size();
    for (const XmlElement& child : childrenOf(element))
        readInline(child, depth + 1);
    link_ = outer;
    if (content_.size() == before)
        document_.add(LossSeverity::Lost, LossCode::UnknownElement, element.name());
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
    payload.xml = std::make_shared<const OpaqueXml>(shellOf(element, parts, part_));
    document_.anchors.push_back({anchor, std::make_shared<const AnchorPayload>(std::move(payload))});
}

void StoryReader::readRun(const XmlElement& element) {
    reportAttributes(element, document_);
    const RunLook own = readRunLook(element.child(wordUri, "rPr"), part_);
    const Run look = lookOf(own);
    bool isFirst = true;
    for (XmlElement child = element.firstChild(); child; child = child.next()) {
        if (child.is(wordUri, "rPr")) {
            if (!std::exchange(isFirst, false))
                document_.add(LossSeverity::Approximated, LossCode::Repeated, child.name());
        } else if ((!isPassing(child) && readFieldPart(element, child, own)) ||
                   (child.is(wordUri, "sym") && readSign(child, look))) {
            continue;
        } else if (child.is(wordUri, "t") || child.is(wordUri, "delText")) {
            reportLeaf(child, document_);
            content_.add(textOf(child), look, document_);
        } else if (const char16_t character = characterOf(child); character != 0) {
            reportLeaf(child, document_);
            content_.add(std::u16string_view(&character, 1), look, document_);
        } else if (child.is(wordUri, "br")) {
            readBreak(child, look);
        } else if (const Ref<Image> image =
                       child.is(wordUri, "drawing") ? readPicture(child, part_) : nullptr) {
            content_.add(image, look, document_);
        } else if (!isPassing(child) && !readMention(child, look)) {
            addOpaque(child, look, true);
        }
    }
}

bool StoryReader::readSign(const XmlElement& element, const Run& look) {
    const char16_t sign = signOf(element.attribute(wordUri, "char").value_or(""));
    const std::u16string font = legalUtf16(element.attribute(wordUri, "font").value_or(""));
    if (sign == 0 || font.empty())
        return false;
    reportLeaf(element, document_, {"font", "char"});
    const auto inFont = [&](const Ref<RunProps>& props) {
        Ref<RunProps>& known = part_.signs[{props, font}];
        if (!known) {
            document_.countKept(4 * font.size());
            RunProps result = *props;
            result.symbolFont = font;
            known = std::make_shared<const RunProps>(std::move(result));
        }
        return known;
    };
    Run own = look;
    own.props = inFont(look.props);
    if (look.marks && look.marks->formatted) { // the font belongs to the old look, too
        RevisionMarks marks = *look.marks;
        PropsChange<RunProps> change = *marks.formatted;
        change.old = inFont(change.old);
        marks.formatted = std::make_shared<const PropsChange<RunProps>>(std::move(change));
        own.marks = std::make_shared<const RevisionMarks>(std::move(marks));
    }
    content_.add(std::u16string_view(&sign, 1), own, document_);
    return true;
}

bool StoryReader::readMention(const XmlElement& element, const Run& look) {
    const bool isNote = element.is(wordUri, "footnoteReference");
    if (isNote && kind_ == StoryKind::Body && document_.notes != nullptr) {
        reportLeaf(element, document_, {"id", "customMarkFollows"});
        NoteRef note;
        note.customMark =
            flagOf(element.attribute(wordUri, "customMarkFollows").value_or("0")).value_or(false);
        note.story = document_.notes->find(element);
        content_.add(std::make_shared<const NoteRef>(note), look, document_);
        return true;
    }
    if (element.is(wordUri, "commentReference") && document_.comments != nullptr) {
        reportLeaf(element, document_, {"id"});
        if (const auto comment = document_.comments->find(element, document_))
            markers_.addReference(*comment, here());
        return true;
    }
    // The mark of the note or comment itself, which stands in front of its text.
    const bool isMark = (kind_ == StoryKind::Footnote && element.is(wordUri, "footnoteRef")) ||
                        (kind_ == StoryKind::Comment && element.is(wordUri, "annotationRef"));
    if (!isMark || paragraph_ != firstParagraph_ || content_.size() != 0)
        return false;
    reportLeaf(element, document_);
    if (kind_ == StoryKind::Footnote)
        numberLook_ = look.props;
    return true;
}

void StoryReader::readBreak(const XmlElement& element, const Run& look) {
    const std::string_view type = element.attribute(wordUri, "type").value_or("textWrapping");
    reportLeaf(element, document_, {"type", "clear"});
    if (type == "page" || type == "column") {
        Break object;
        object.kind = type == "page" ? BreakKind::Page : BreakKind::Column;
        content_.add(std::make_shared<const Break>(object), look, document_);
        return;
    }
    // Where the text goes on beside a picture, or another kind that we do not know: an ordinary line break.
    const auto clear = element.attribute(wordUri, "clear");
    if (type != "textWrapping" || (clear && *clear != "none"))
        document_.add(LossSeverity::Lost, LossCode::UnsupportedValue,
                      std::string(element.name()) + " " + std::string(clear.value_or(type)));
    content_.add(u"\n", look, document_);
}

void StoryReader::addOpaque(const XmlElement& element, const Run& look, bool isInRun) {
    OpaqueXml xml = isInRun ? opaqueOf(element, part_) : opaqueBesideRuns(element, part_);
    if (loose_ != nullptr) {
        addMarker(std::move(xml), MarkerRole::FieldCode, *loose_, look);
        return;
    }
    OpaqueInline object;
    object.xml = std::make_shared<const OpaqueXml>(std::move(xml));
    document_.add(LossSeverity::Preserved, LossCode::UnknownElement, element.name(), here());
    content_.add(std::make_shared<const OpaqueInline>(std::move(object)), look, document_);
}

} // namespace de
