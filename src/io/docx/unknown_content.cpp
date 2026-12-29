#include "io/docx/unknown_content.h"

#include "core/text/legal_text.h"
#include "io/base/unicode.h"
#include "io/docx/part_name.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace de {

namespace {

constexpr std::string_view mathUri = "http://schemas.openxmlformats.org/officeDocument/2006/math";

RelationshipRef resolved(const XmlAttribute& attribute, const PartReading& part) {
    const Relationship* const found = part.find(attribute.value);
    part.document.countKept(sizeof(RelationshipRef) + attribute.name.size() + attribute.value.size() +
                            (found == nullptr ? 0 : found->type.size() + found->target.size()));
    RelationshipRef result{std::string(attribute.name), std::string(attribute.value), {}, {}, false};
    if (found != nullptr) {
        result.type = found->type;
        result.external = found->external;
        const auto name = found->external ? std::nullopt : resolveTarget(part.name, found->target);
        result.target = name ? "/" + *name : found->target;
    }
    return result;
}

// What the user sees in the place of the element, by its name or the kind of a drawing in it.
std::u16string_view labelOf(const XmlElement& element) {
    struct Label {
        std::string_view name;
        std::u16string_view label;
    };
    static constexpr std::array labels{Label{"chart", u"Chart"},
                                       Label{"relIds", u"Diagram"},
                                       Label{"pic", u"Picture"},
                                       Label{"wsp", u"Shape"},
                                       Label{"wgp", u"Shapes"},
                                       Label{"wpc", u"Drawing"},
                                       Label{"pict", u"Drawing"},
                                       Label{"object", u"Object"},
                                       Label{"oMath", u"Equation"},
                                       Label{"oMathPara", u"Equation"},
                                       Label{"altChunk", u"Embedded document"},
                                       Label{"checkBox", u"Checkbox"},
                                       Label{"endnoteReference", u"Endnote"},
                                       Label{"footnoteReference", u"Footnote"}};
    const auto found = std::ranges::find(labels, element.localName(), &Label::name);
    return found == labels.end() ? std::u16string_view{} : found->label;
}

// As the value of an attribute.
std::string escaped(std::string_view text) {
    std::string result;
    for (const char c : text)
        switch (c) {
        case '&':
            result += "&amp;";
            break;
        case '<':
            result += "&lt;";
            break;
        case '"':
            result += "&quot;";
            break;
        default:
            result += c;
        }
    return result;
}

} // namespace

bool isRelationshipId(const XmlAttribute& attribute) {
    return attribute.namespaceUri == relationshipUri ||
           (attribute.namespaceUri == officeUri && attribute.localName == "relid");
}

std::string legalUtf8(std::string_view text) {
    std::string result(text);
    for (std::size_t at = result.find("\xEF\xBF\xBC"); at != std::string::npos;
         at = result.find("\xEF\xBF\xBC", at + 3))
        result[at + 2] = '\xBD';
    return result;
}

std::u16string legalUtf16(std::string_view text) { return legalText(toUtf16(text)); }

OpaqueXml opaqueOf(const XmlElement& element, const PartReading& part) {
    OpaqueXml result;
    result.xml = legalUtf8(element.xml());
    result.namespaces = element.namespaces();
    std::size_t size = sizeof(OpaqueXml) + result.xml.size();
    for (const NamespaceBinding& each : result.namespaces)
        size += sizeof(each) + each.prefix.size() + each.uri.size();
    part.document.countKept(size); // one copy too late, of what is in the file once
    forEachElement(element, [&](const XmlElement& each) {
        for (const XmlAttribute& attribute : each.attributes())
            if (isRelationshipId(attribute))
                result.relationships.push_back(resolved(attribute, part));
        if (result.label.empty())
            result.label = labelOf(each);
        const bool isNote = each.is(wordUri, "footnoteReference");
        if (isNote || each.is(wordUri, "commentReference")) {
            const std::string_view id = each.attribute(wordUri, "id").value_or("");
            part.document.countKept(sizeof(std::string) + id.size());
            (isNote ? part.document.keptNotes : part.document.keptComments).emplace(id);
        }
        return true;
    });
    std::string text;
    forEachElement(element, [&](const XmlElement& each) {
        if (each.is(compatibilityNamespace, "Fallback")) // says the same again, for older programs
            return false;
        if (each.is(wordUri, "t") || each.is(mathUri, "t"))
            text += each.text();
        else if (each.is(wordUri, "p") && !text.empty())
            text += ' ';
        return true;
    });
    part.document.countKept(2 * (result.label.size() + text.size()));
    result.plainText = legalUtf16(text);
    return result;
}

bool isBesideRuns(const XmlElement& element) {
    static constexpr std::array<std::string_view, 31> inRuns{"br",
                                                             "t",
                                                             "contentPart",
                                                             "delText",
                                                             "instrText",
                                                             "delInstrText",
                                                             "noBreakHyphen",
                                                             "softHyphen",
                                                             "dayShort",
                                                             "monthShort",
                                                             "yearShort",
                                                             "dayLong",
                                                             "monthLong",
                                                             "yearLong",
                                                             "annotationRef",
                                                             "footnoteRef",
                                                             "endnoteRef",
                                                             "separator",
                                                             "continuationSeparator",
                                                             "sym",
                                                             "pgNum",
                                                             "cr",
                                                             "tab",
                                                             "object",
                                                             "pict",
                                                             "fldChar",
                                                             "ruby",
                                                             "footnoteReference",
                                                             "endnoteReference",
                                                             "drawing",
                                                             "ptab"};
    if (element.namespaceUri() == mathUri)
        return true;
    if (element.is(compatibilityNamespace, "AlternateContent")) {
        for (XmlElement choice = element.firstChild(); choice; choice = choice.next())
            if (const XmlElement first = choice.firstChild())
                return isBesideRuns(first);
        return false;
    }
    return element.namespaceUri() == wordUri && element.localName() != "commentReference" &&
           std::ranges::find(inRuns, element.localName()) == inRuns.end();
}

OpaqueXml opaqueBesideRuns(const XmlElement& element, const PartReading& part) {
    OpaqueXml result = opaqueOf(element, part);
    const auto word = std::ranges::find(result.namespaces, "w", &NamespaceBinding::prefix);
    if (isBesideRuns(element) || (word != result.namespaces.end() && word->uri != wordUri))
        return result;
    if (word == result.namespaces.end())
        result.namespaces.push_back({"w", std::string(wordUri)});
    const std::string name = "w:" + std::string(keptRuns) + ">";
    result.xml = "<" + name + result.xml + "</" + name;
    return result;
}

OpaqueXml opaqueOfRuns(std::span<const RunParts> runs, const PartReading& part) {
    OpaqueXml result;
    result.namespaces.push_back({"w", std::string(wordUri)});
    const auto add = [&](const XmlElement& element) {
        OpaqueXml kept = opaqueOf(element, part);
        std::string own; // what a prefix means here, if it means something else in another part of the field
        for (NamespaceBinding& each : kept.namespaces) {
            const auto known = std::ranges::find(result.namespaces, each.prefix, &NamespaceBinding::prefix);
            if (known == result.namespaces.end())
                result.namespaces.push_back(std::move(each));
            else if (known->uri != each.uri)
                own.append(each.prefix.empty() ? " xmlns" : " xmlns:" + each.prefix)
                    .append("=\"")
                    .append(escaped(each.uri))
                    .append("\"");
        }
        kept.xml.insert(1 + element.name().size(), own);
        result.xml += kept.xml;
        std::ranges::move(kept.relationships, std::back_inserter(result.relationships));
        if (result.label.empty())
            result.label = std::move(kept.label);
        result.plainText += kept.plainText;
    };
    result.xml = "<w:" + std::string(keptRuns) + ">";
    for (const RunParts& each : runs) {
        result.xml += "<w:r>";
        if (const XmlElement look = each.run.child(wordUri, "rPr"))
            add(look);
        for (const XmlElement& child : each.children)
            add(child);
        result.xml += "</w:r>";
    }
    result.xml += "</w:" + std::string(keptRuns) + ">";
    return result;
}

std::u16string boundTextOf(std::span<const XmlElement> children) {
    std::string text;
    for (const XmlElement& child : children)
        forEachElement(child, [&](const XmlElement& each) {
            if (each.is(wordUri, "t"))
                text += each.text();
            return true;
        });
    std::erase_if(text, [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
    return legalUtf16(text);
}

namespace {

// The attribute with the stored value, or nothing.
std::string_view storedValueOf(const XmlElement& control) {
    if (control.is(wordUri, "date"))
        return "fullDate";
    return control.is(wordUri, "comboBox") || control.is(wordUri, "dropDownList") ? "lastValue" : "";
}

} // namespace

std::vector<XmlElement> bindingsOf(const XmlElement& wrapper) {
    std::vector<XmlElement> result;
    const XmlElement props = wrapper.child(wordUri, "sdtPr");
    if (!props)
        return result;
    for (const XmlElement& each :
         {props.child(wordUri, "dataBinding"), props.child(word2012Uri, "dataBinding"),
          props.child(wordUri, "showingPlcHdr")})
        if (each)
            result.push_back(each);
    for (const XmlElement& each : {props.child(wordUri, "date"), props.child(wordUri, "comboBox"),
                                   props.child(wordUri, "dropDownList")})
        if (each && each.attribute(wordUri, storedValueOf(each)))
            result.push_back(each);
    if (const XmlElement box = props.child(word2010Uri, "checkbox"))
        if (const XmlElement checked = box.child(word2010Uri, "checked"))
            result.push_back(checked);
    return result;
}

void removeBinding(const XmlElement& wrapper, const XmlElement& binding) {
    const XmlElement props = wrapper.child(wordUri, "sdtPr");
    if (const std::string_view value = storedValueOf(binding); !value.empty())
        binding.removeAttribute(wordUri, value);
    else if (binding.is(word2010Uri, "checked"))
        props.child(word2010Uri, "checkbox").remove(binding);
    else
        props.remove(binding);
}

OpaqueXml shellOf(const XmlElement& wrapper, const WrapperParts& parts, const PartReading& part) {
    part.document.countKept(2 * parts.boundText.size());
    for (const XmlElement& child : parts.children)
        parts.holder.remove(child);
    if (const XmlElement props = wrapper.child(wordUri, "sdtPr"))
        if (const XmlElement lock = props.child(wordUri, "lock");
            lock && lock.attribute(wordUri, "val").value_or("unlocked") != "unlocked")
            part.document.add(LossSeverity::Preserved, LossCode::NotShown, lock.name());
    OpaqueXml result = opaqueOf(wrapper, part);
    result.plainText = parts.boundText;
    return result;
}

std::vector<XmlElement> childrenOf(const XmlElement& element) {
    std::vector<XmlElement> result;
    for (XmlElement child = element.firstChild(); child; child = child.next())
        result.push_back(child);
    return result;
}

std::vector<XmlElement> alternativeOf(const XmlElement& element) {
    if (!element.is(compatibilityNamespace, "AlternateContent"))
        return {};
    const XmlElement fallback = element.child(compatibilityNamespace, "Fallback");
    return fallback ? childrenOf(fallback) : std::vector<XmlElement>();
}

bool isWrapper(const XmlElement& element, bool isInParagraph) {
    if (element.namespaceUri() != wordUri)
        return false;
    static constexpr std::array<std::string_view, 6> names{"sdt",       "customXml", "smartTag",
                                                           "fldSimple", "dir",       "bdo"};
    const auto end = isInParagraph ? names.end() : names.begin() + 2;
    return std::find(names.begin(), end, element.localName()) != end;
}

WrapperParts partsOf(const XmlElement& wrapper) {
    const bool isControl = wrapper.localName() == "sdt";
    WrapperParts result{isControl ? wrapper.child(wordUri, "sdtContent") : wrapper, {}, {}};
    for (XmlElement child = result.holder.firstChild(); child; child = child.next()) {
        const bool isAboutWrapper = !isControl && child.namespaceUri() == wordUri &&
                                    (child.localName() == "customXmlPr" ||
                                     child.localName() == "smartTagPr" || child.localName() == "fldData");
        if (!isAboutWrapper)
            result.children.push_back(child);
    }
    if (!bindingsOf(wrapper).empty())
        result.boundText = boundTextOf(result.children);
    return result;
}

bool isPassing(const XmlElement& element) {
    return element.namespaceUri() == wordUri &&
           (element.localName() == "proofErr" || element.localName() == "lastRenderedPageBreak");
}

bool isPassing(const XmlAttribute& attribute) {
    return attribute.name == "xml:space" ||
           (attribute.namespaceUri == compatibilityNamespace && attribute.localName == "Ignorable") ||
           (attribute.namespaceUri == wordUri && attribute.localName.starts_with("rsid")) ||
           (attribute.namespaceUri == word2010Uri &&
            (attribute.localName == "paraId" || attribute.localName == "textId"));
}

void reportAttributes(const XmlElement& element, DocxReading& document,
                      std::initializer_list<std::string_view> known) {
    for (const XmlAttribute& attribute : element.attributes()) {
        const bool isTime = attribute.namespaceUri == dateUtcUri; // says w:date again
        const bool isKnown = (isTime || attribute.namespaceUri == wordUri) &&
                             std::ranges::find(known, isTime ? "date" : attribute.localName) != known.end();
        if (!isKnown && !isPassing(attribute))
            document.add(LossSeverity::Lost, LossCode::UnknownElement,
                         std::string(element.name()) + " " + std::string(attribute.name));
    }
}

void reportLeaf(const XmlElement& element, DocxReading& document,
                std::initializer_list<std::string_view> known) {
    reportAttributes(element, document, known);
    for (XmlElement child = element.firstChild(); child; child = child.next())
        if (!isPassing(child))
            document.add(LossSeverity::Lost, LossCode::UnknownElement, child.name());
}

void reportUnknown(const UnknownProps& unknown, DocxReading& document) {
    for (const OpaqueXml& element : unknown.elements)
        document.add(LossSeverity::Lost, LossCode::UnknownElement, element.xml);
    for (const UnknownAttribute& each : unknown.attributes)
        document.add(LossSeverity::Lost, LossCode::UnknownElement, each.element + " " + each.name);
}

} // namespace de
