#include "io/base/unicode.h"
#include "io/docx/part_name.h"
#include "io/docx/property_writers.h"
#include "io/docx/side_parts.h"
#include "io/docx/unknown_content.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace de {

namespace {

// The children of w:settings in the order of CT_Settings (ECMA-376 part 1, annex A.1), up to the last one of
// ours.
constexpr std::array settingsOrder{"writeProtection",
                                   "view",
                                   "zoom",
                                   "removePersonalInformation",
                                   "removeDateAndTime",
                                   "doNotDisplayPageBoundaries",
                                   "displayBackgroundShape",
                                   "printPostScriptOverText",
                                   "printFractionalCharacterWidth",
                                   "printFormsData",
                                   "embedTrueTypeFonts",
                                   "embedSystemFonts",
                                   "saveSubsetFonts",
                                   "saveFormsData",
                                   "mirrorMargins",
                                   "alignBordersAndEdges",
                                   "bordersDoNotSurroundHeader",
                                   "bordersDoNotSurroundFooter",
                                   "gutterAtTop",
                                   "hideSpellingErrors",
                                   "hideGrammaticalErrors",
                                   "activeWritingStyle",
                                   "proofState",
                                   "formsDesign",
                                   "attachedTemplate",
                                   "linkStyles",
                                   "stylePaneFormatFilter",
                                   "stylePaneSortMethod",
                                   "documentType",
                                   "mailMerge",
                                   "revisionView",
                                   "trackRevisions",
                                   "doNotTrackMoves",
                                   "doNotTrackFormatting",
                                   "documentProtection",
                                   "autoFormatOverride",
                                   "styleLockTheme",
                                   "styleLockQFSet",
                                   "defaultTabStop",
                                   "autoHyphenation",
                                   "consecutiveHyphenLimit",
                                   "hyphenationZone",
                                   "doNotHyphenateCaps",
                                   "showEnvelope",
                                   "summaryLength",
                                   "clickAndTypeStyle",
                                   "defaultTableStyle",
                                   "evenAndOddHeaders",
                                   "bookFoldRevPrinting",
                                   "bookFoldPrinting",
                                   "bookFoldPrintingSheets",
                                   "drawingGridHorizontalSpacing",
                                   "drawingGridVerticalSpacing",
                                   "displayHorizontalDrawingGridEvery",
                                   "displayVerticalDrawingGridEvery",
                                   "doNotUseMarginsForDrawingGridOrigin",
                                   "drawingGridHorizontalOrigin",
                                   "drawingGridVerticalOrigin",
                                   "doNotShadeFormData",
                                   "noPunctuationKerning",
                                   "characterSpacingControl",
                                   "printTwoOnOne",
                                   "strictFirstAndLastChars",
                                   "noLineBreaksAfter",
                                   "noLineBreaksBefore",
                                   "savePreviewPicture",
                                   "doNotValidateAgainstSchema",
                                   "saveInvalidXml",
                                   "ignoreMixedContent",
                                   "alwaysShowPlaceholderText",
                                   "doNotDemarcateInvalidXml",
                                   "saveXmlDataOnly",
                                   "useXSLTWhenSaving",
                                   "saveThroughXslt",
                                   "showXMLTags",
                                   "alwaysMergeEmptyNamespace",
                                   "updateFields",
                                   "hdrShapeDefaults",
                                   "footnotePr"};

std::size_t rankOf(const XmlElement& element) {
    if (element.namespaceUri() != wordUri)
        return settingsOrder.size();
    return static_cast<std::size_t>(std::ranges::find(settingsOrder, element.localName()) -
                                    settingsOrder.begin());
}
std::size_t rankOf(std::string_view name) {
    return static_cast<std::size_t>(std::ranges::find(settingsOrder, name) - settingsOrder.begin());
}

bool sameOwn(DocSettings a, DocSettings b) {
    a.unknown = b.unknown = {};
    return a == b;
}

// The element of ours in a draft of its own. Empty: it is left out.
PropDraft draftOf(DocxWriting& document, std::string_view name, const XmlElement& old,
                  bool hasNewSeparators) {
    const DocSettings& settings = *document.document.settings;
    PropDraft around(document.props, "settings");
    if ((name == "trackRevisions" && settings.trackChanges) ||
        (name == "evenAndOddHeaders" && settings.evenAndOddHeaders)) {
        writeOnOff(around, name, true);
    } else if (name == "defaultTabStop") {
        around.add(name).attribute("val", inUnits(settings.defaultTabStop, twip));
    } else if (name == "footnotePr") {
        PropDraft& notes = around.add(name, &placeIn<&noteRules>);
        notes.children(noteRules(), settings.footnotes);
        UnknownProps kept;
        bool hasSeparators = false;
        for (const XmlElement& child : old ? childrenOf(old) : std::vector<XmlElement>()) {
            const bool isSeparatorId = child.is(wordUri, "footnote");
            hasSeparators = hasSeparators || isSeparatorId;
            if (isSeparatorId || child.is(wordUri, "pos"))
                kept.elements.push_back({child.xml(), child.namespaces(), {}, {}, {}});
        }
        for (const std::string_view id : {"-1", "0"})
            if (hasNewSeparators && !hasSeparators)
                kept.elements.push_back({"<w:footnote w:id=\"" + std::string(id) + "\"/>",
                                         {{"w", std::string(wordUri)}},
                                         {},
                                         {},
                                         {}});
        notes.addKept(kept, [](const PropDraft&) { return true; });
    }
    return around;
}

constexpr std::array<std::string_view, 4> ownSettings{"trackRevisions", "defaultTabStop", "evenAndOddHeaders",
                                                      "footnotePr"}; // in their order

void writeCompatibility(XmlWriter& out) {
    out.start("w:compat");
    for (const auto& [name, value] :
         {std::pair("compatibilityMode", "15"), std::pair("overrideTableStyleFontSizeAndJustification", "1"),
          std::pair("enableOpenTypeFeatures", "1"), std::pair("doNotFlipMirrorIndents", "1"),
          std::pair("differentiateMultirowTableHeaders", "1")}) {
        out.start("w:compatSetting");
        out.attribute("w:name", std::string_view(name));
        out.attribute("w:uri", std::string_view("http://schemas.microsoft.com/office/word"));
        out.attribute("w:val", std::string_view(value));
        out.end();
    }
    out.end();
}

} // namespace

void writeSettings(PartWriting& main, bool hasNewSeparators) {
    DocxWriting& document = main.document;
    const std::string relationship = officeRelationship("settings");
    const DocxWriting::Beside beside = document.besideMain(relationship, "word/settings.xml");
    const Limits limits;
    std::optional<XmlDocument> xml;
    DocSettings before;
    if (beside.original != nullptr) {
        auto parsed = OpcPackage::xmlOf(*beside.original, limits, document.cancel);
        document.checkStop();
        if (parsed && parsed.value().root().is(wordUri, "settings")) {
            xml = std::move(parsed).value();
            before = readSettings(xml->root(), document.props.scratch());
        }
    }
    const bool isDamaged = beside.original != nullptr && !xml;
    if (beside.original != nullptr && !hasNewSeparators && sameOwn(before, *document.document.settings)) {
        main.relationshipTo(relationship, beside.name, false);
        return;
    }
    if (isDamaged)
        document.add(LossSeverity::Lost, LossCode::DamagedPart, beside.name);

    XmlWriter out;
    const KeptXml asIs = [](const OpaqueXml& kept) { return kept.xml; };
    std::vector<XmlElement> children;
    if (xml) {
        const XmlElement root = xml->root();
        out.start(root.name());
        bool hasPrefix = false;
        for (const NamespaceBinding& each : root.declarations()) {
            out.attribute(each.prefix.empty() ? "xmlns" : "xmlns:" + each.prefix, each.uri);
            hasPrefix = hasPrefix || each.prefix == "w";
        }
        if (!hasPrefix)
            out.attribute("xmlns:w", wordUri);
        for (const XmlAttribute& each : root.attributes())
            out.attribute(each.name, each.value);
        children = childrenOf(root);
    } else {
        document.writeRoot(out, "w:settings");
    }
    std::size_t next = 0; // of ours
    const auto writeOwn = [&](std::size_t before_) {
        for (; next < ownSettings.size() && rankOf(ownSettings.at(next)) < before_; ++next) {
            const auto old = std::ranges::find_if(
                children, [&](const XmlElement& each) { return each.is(wordUri, ownSettings.at(next)); });
            draftOf(document, ownSettings.at(next), old == children.end() ? XmlElement() : *old,
                    hasNewSeparators)
                .writeChildren(out, asIs);
        }
    };
    for (const XmlElement& child : children) {
        if (child.namespaceUri() == wordUri &&
            std::ranges::find(ownSettings, child.localName()) != ownSettings.end())
            continue;
        writeOwn(rankOf(child));
        out.raw(child.xml(), child.namespaces());
    }
    writeOwn(settingsOrder.size());
    if (!xml)
        writeCompatibility(out);
    out.end();
    document.setPart(beside.name, wordType("settings"), out.finish());
    main.relationshipTo(relationship, beside.name, false);
}

// ---- docProps ----

namespace {

constexpr std::string_view coreUri =
    "http://schemas.openxmlformats.org/package/2006/metadata/core-properties";
constexpr std::string_view elementsUri = "http://purl.org/dc/elements/1.1/";
constexpr std::string_view termsUri = "http://purl.org/dc/terms/";
constexpr std::string_view coreRelationship =
    "http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties";

void declare(XmlWriter& out, const std::string& prefix, std::string_view uri) {
    if (!out.isDeclared(prefix, uri))
        out.attribute("xmlns:" + prefix, uri);
}

void writeTime(XmlWriter& out, std::string_view name, const std::string& time) {
    out.start(name);
    declare(out, "dcterms", termsUri);
    declare(out, "xsi", "http://www.w3.org/2001/XMLSchema-instance");
    out.attribute("xsi:type", std::string_view("dcterms:W3CDTF"));
    out.text(time);
    out.end();
}

// Adds a part that the package itself names.
void addToPackage(DocxWriting& document, const std::string& name, std::string type,
                  std::string_view relationship, std::string_view xml) {
    document.setPart(name, std::move(type), xml);
    const auto old = document.package.relationships("");
    std::vector<Relationship> all(old.begin(), old.end());
    std::string id;
    for (std::size_t number = all.size() + 1;
         id.empty() || std::ranges::find(all, id, &Relationship::id) != all.end(); ++number)
        id = "rId" + std::to_string(number);
    all.push_back({id, std::string(relationship), name, false});
    DocxWriting::check(document.package.setRelationships("", std::move(all)));
}

} // namespace

void writeProperties(DocxWriting& document) {
    const ExportContext& context = document.context;
    const Part* old = nullptr;
    for (const Relationship& each : document.package.relationships(""))
        if (each.type == coreRelationship && !each.external)
            if (const auto name = resolveTarget("", each.target); name && old == nullptr)
                old = document.package.find(*name);
    if (old != nullptr) {
        const auto xml = OpcPackage::xmlOf(*old, Limits(), document.cancel);
        document.checkStop();
        if (!xml || !xml.value().root().is(coreUri, "coreProperties"))
            return;
        const XmlElement root = xml.value().root();
        XmlWriter out;
        out.start(root.name());
        for (const NamespaceBinding& each : root.declarations())
            out.attribute(each.prefix.empty() ? "xmlns" : "xmlns:" + each.prefix, each.uri);
        for (const XmlAttribute& each : root.attributes())
            out.attribute(each.name, each.value);
        for (const XmlElement& child : childrenOf(root)) {
            // Whoever changed the file before did not make this change.
            const bool isReplaced =
                (child.is(termsUri, "modified") && !context.time.empty()) ||
                (child.is(coreUri, "lastModifiedBy") && (!context.author.empty() || !context.time.empty()));
            if (!isReplaced)
                out.raw(child.xml(), child.namespaces());
        }
        if (!context.author.empty()) {
            out.start("cp:lastModifiedBy");
            declare(out, "cp", coreUri);
            out.text(context.author);
            out.end();
        }
        if (!context.time.empty())
            writeTime(out, "dcterms:modified", context.time);
        out.end();
        const std::string name = old->entry.name;
        const std::string type = old->contentType;
        document.setPart(name, type, out.finish());
        return;
    }
    if (context.author.empty() && context.time.empty() && !document.isNew)
        return;
    XmlWriter core;
    core.start("cp:coreProperties");
    core.attribute("xmlns:cp", coreUri);
    core.attribute("xmlns:dc", elementsUri);
    if (!context.author.empty()) {
        for (const std::string_view name : {"dc:creator", "cp:lastModifiedBy"}) {
            if (name == "dc:creator" && !document.isNew)
                continue; // we do not know who made it
            core.start(name);
            core.text(context.author);
            core.end();
        }
    }
    if (!context.time.empty()) {
        if (document.isNew)
            writeTime(core, "dcterms:created", context.time);
        writeTime(core, "dcterms:modified", context.time);
    }
    core.end();
    std::string name = "docProps/core.xml";
    if (document.package.find(name) != nullptr)
        name = document.newPartName("docProps/core", ".xml");
    addToPackage(document, name, "application/vnd.openxmlformats-package.core-properties+xml",
                 coreRelationship, core.finish());
    if (!document.isNew)
        return;
    XmlWriter app;
    app.start("Properties");
    app.attribute("xmlns", std::string_view(
                               "http://schemas.openxmlformats.org/officeDocument/2006/extended-properties"));
    app.start("Application");
    app.text(std::string_view("Editions"));
    app.end();
    app.end();
    addToPackage(document, "docProps/app.xml",
                 "application/vnd.openxmlformats-officedocument.extended-properties+xml",
                 officeRelationship("extended-properties"), app.finish());
}

} // namespace de
