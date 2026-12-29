#pragma once

#include "core/model/opaque.h"
#include "io/docx/docx_reading.h"
#include "io/docx/xml.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Internal to the .docx importer: content that is kept without being understood (SPEC 8.4).

// Whether the value is the ID of a relationship: r:id and its like, and o:relid of older drawings.
bool isRelationshipId(const XmlAttribute& attribute);

// UTF-8 text from the file as the model may hold it. Only U+FFFC can be in XML and not in the model.
std::string legalUtf8(std::string_view text);
std::u16string legalUtf16(std::string_view text);

// The whole element with the relationships that it names. The target of an internal one is the name of the
// part with a slash in front, which is right from every part.
OpaqueXml opaqueOf(const XmlElement& element, const PartReading& part);

// The same for these children of runs, and with them the w:rPr of each run. The runs are in one element
// that no schema has. It stands for nothing but its content, and is never written.
inline constexpr std::string_view keptRuns = "kept";
struct RunParts {
    XmlElement run;
    std::vector<XmlElement> children;
};
OpaqueXml opaqueOfRuns(std::span<const RunParts> runs, const PartReading& part);

// Whether kept content stands beside runs and not in one. By the schema (EG_RunInnerContent); what other
// namespaces have is put into a run.
bool isBesideRuns(const XmlElement& element);

// The same as opaqueOf() for an element beside runs. One that should be in a run is put into such an element
// too, so that it gets back to its wrong place: in a run it could become text, or part of a field.
OpaqueXml opaqueBesideRuns(const XmlElement& element, const PartReading& part);

// Calls visit() for the element and all in it, in the order of the file, except what is in an element for
// which it returns false.
template <class Visit> void forEachElement(const XmlElement& top, const Visit& visit) {
    std::vector<XmlElement> path{top}; // not deeper than the limit for XML
    while (!path.empty()) {
        XmlElement next = visit(path.back()) ? path.back().firstChild() : XmlElement();
        while (!next && !path.empty()) {
            if (path.size() > 1) // what follows the first one does not belong to it
                next = path.back().next();
            path.pop_back();
        }
        if (next)
            path.push_back(next);
    }
}

// The text of a content control that Word overwrites or treats as a hint if it is that of the file, without
// spaces: shellOf() keeps it in plainText, and the writer compares.
std::u16string boundTextOf(std::span<const XmlElement> children);
// What in a content control makes Word show another text than the one in it, or says what that text was: the
// links to other data, the flag that the text only stands for one, and what has the stored value of a date, a
// list or a check box.
std::vector<XmlElement> bindingsOf(const XmlElement& wrapper);
// Takes one of them out of the control, of a date or a list only the stored value.
void removeBinding(const XmlElement& wrapper, const XmlElement& binding);

std::vector<XmlElement> childrenOf(const XmlElement& element);

// What the Fallback of an mc:AlternateContent has, for programs that do not know its Choice. Nothing for any
// other element.
std::vector<XmlElement> alternativeOf(const XmlElement& element);

// An element that wraps around content that we know, in a paragraph or around blocks, rows and cells.
struct WrapperParts {
    XmlElement holder; // what the content is directly in; none if there is no place for any
    std::vector<XmlElement> children;
    std::u16string boundText; // see boundTextOf(). Only if something binds it
};
bool isWrapper(const XmlElement& element, bool isInParagraph);
WrapperParts partsOf(const XmlElement& wrapper);

// The wrapper as opaqueOf() gives it, without the children, which are taken out of it and must not be used
// afterwards. Their place is behind all that is left of the holder.
OpaqueXml shellOf(const XmlElement& wrapper, const WrapperParts& parts, const PartReading& part);

// Whether the element says nothing about the document itself, but how it was last edited or laid out. It is
// left out without a report.
bool isPassing(const XmlElement& element);
// The same, or about the XML alone: xml:space, and mc:Ignorable, which stays in the package with its root.
bool isPassing(const XmlAttribute& attribute);

// Reports the attributes of an element that has no place for them, except these of WordprocessingML.
void reportAttributes(const XmlElement& element, DocxReading& document,
                      std::initializer_list<std::string_view> known = {});
// The same, and all children too: for an element that should have none.
void reportLeaf(const XmlElement& element, DocxReading& document,
                std::initializer_list<std::string_view> known = {});

// The same for what is kept beside properties that have no place in the model.
void reportUnknown(const UnknownProps& unknown, DocxReading& document);

} // namespace de
