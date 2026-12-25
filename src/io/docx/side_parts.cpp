#include "io/docx/side_parts.h"

#include "io/base/unicode.h"
#include "io/docx/notes_reader.h"
#include "io/docx/part_name.h"
#include "io/docx/story_writer.h"
#include "io/docx/unknown_content.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <utility>

namespace de {

std::string wordType(std::string_view kind) {
    return "application/vnd.openxmlformats-officedocument.wordprocessingml." + std::string(kind) + "+xml";
}
std::string officeRelationship(std::string_view kind) {
    return std::string(relationshipUri) + "/" + std::string(kind);
}

std::optional<std::string> partFor(DocxWriting& document, std::string_view relationship,
                                   std::string_view newName, std::string_view root, bool hasContent) {
    const DocxWriting::Beside beside = document.besideMain(relationship, newName);
    if (!hasContent && beside.original == nullptr)
        return {};
    // The importer reads nothing from a part that is no XML, or that has another root, either.
    bool isDamaged = false;
    if (beside.original != nullptr) {
        const auto xml = OpcPackage::xmlOf(*beside.original, Limits(), document.cancel);
        document.checkStop();
        const auto uri = std::ranges::find(document.namespaces(), root.substr(0, root.find(':')),
                                           &NamespaceBinding::prefix);
        isDamaged = !xml || !xml.value().root().is(uri->uri, root.substr(root.find(':') + 1));
    }
    if (isDamaged && !hasContent)
        return {};
    if (isDamaged)
        document.add(LossSeverity::Lost, LossCode::DamagedPart, beside.name);
    return beside.name;
}

namespace {

// A part whose root is an element with properties of its own.
template <class P, auto Rules>
void writeSheet(PartWriting& main, const P& sheet, bool hasContent, std::string_view kind) {
    DocxWriting& document = main.document;
    const std::string relationship = officeRelationship(kind);
    const auto name = partFor(document, relationship, "word/" + std::string(kind) + ".xml",
                              "w:" + std::string(kind), hasContent);
    if (!name)
        return;
    PartWriting part(document, *name);
    PropDraft draft(document.props, kind, &placeIn<Rules>);
    document.props.fill<P, Rules>(draft, sheet);
    document.checkStop();
    document.writeRoot(part.out, "w:" + std::string(kind));
    draft.writeAttributes(part.out);
    draft.writeChildren(part.out, [&](const OpaqueXml& kept) { return part.xmlOf(kept); });
    part.out.end();
    part.finish(wordType(kind));
    main.relationshipTo(relationship, *name, false);
}

// The elements of the original part of the notes, with a reader for what they refer to.
struct OldNotes {
    OldNotes(const DocxWriting& document, const Part& part)
        : reading{*document.document.original, limits, document.cancel}, inside(reading, part),
          xml(reading.xmlOf(part, wordUri, {"footnotes"})), root(xml ? xml->root() : XmlElement()) {}

    Limits limits;
    DocxReading reading;
    PartReading inside;
    std::optional<XmlDocument> xml;
    XmlElement root;
};
std::unique_ptr<OldNotes> oldNotesOf(const DocxWriting& document) {
    const Part* const part =
        document.besideMain(officeRelationship("footnotes"), "word/footnotes.xml").original;
    if (part == nullptr || part->isDamaged)
        return nullptr;
    auto result = std::make_unique<OldNotes>(document, *part);
    return result->root ? std::move(result) : nullptr;
}

// By the name of the style, which is the same in every language.
Ref<RunProps> lookOfNewNumbers(const StyleSheet& styles) {
    RunProps look;
    for (const Ref<Style>& style : styles.styles)
        if (style->kind == StyleKind::Character && toUtf8(style->name) == "footnote reference")
            look.style = style->id;
    if (!look.style)
        look.verticalPosition = VerticalPosition::Superscript;
    return std::make_shared<const RunProps>(std::move(look));
}

} // namespace

void writeStyles(PartWriting& main) {
    const StyleSheet& styles = *main.document.document.styles;
    writeSheet<StyleSheet, &styleSheetRules>(main, styles, styles != StyleSheet(), "styles");
}

void writeNumbering(PartWriting& main) {
    const Numbering& numbering = *main.document.document.numbering;
    writeSheet<Numbering, &numberingRules>(main, numbering, numbering != Numbering(), "numbering");
}

void writeHeaders(DocxWriting& document) {
    for (const auto& [id, name] : document.headers()) {
        const Ref<Story> story = document.document.stories->find(id);
        const bool isHeader = story->kind == StoryKind::Header;
        PartWriting part(document, name);
        document.writeRoot(part.out, isHeader ? "w:hdr" : "w:ftr");
        StoryWriter(part).write(story->blocks);
        part.out.end();
        part.finish(wordType(isHeader ? "header" : "footer"));
    }
}

void useNoteIds(DocxWriting& document) {
    const std::unique_ptr<OldNotes> old = oldNotesOf(document);
    std::vector<std::string> ids;
    if (old)
        for (const XmlElement& note : childrenOf(old->root))
            ids.emplace_back(note.attribute(wordUri, "id").value_or(""));
    document.useNoteIds(ids);
}

bool writeNotes(PartWriting& main) {
    DocxWriting& document = main.document;
    const std::string relationship = officeRelationship("footnotes");
    const auto name =
        partFor(document, relationship, "word/footnotes.xml", "w:footnotes", !document.notes().empty());
    if (!name)
        return false;
    PartWriting part(document, *name);
    document.writeRoot(part.out, "w:footnotes");
    const std::unique_ptr<OldNotes> old = oldNotesOf(document);
    std::set<std::string> written;
    for (const StoryId id : document.notes())
        written.insert(document.idOfNote({id, false}));
    if (old) {
        for (const XmlElement& note : childrenOf(old->root)) {
            const std::string id(note.attribute(wordUri, "id").value_or(""));
            // Beside the separators, what only something kept refers to, such as a text box.
            if (note.is(wordUri, "footnote") &&
                (isSeparator(note) ||
                 (!written.contains(id) && document.isMentioned("footnoteReference", id))))
                part.raw(opaqueOf(note, old->inside));
        }
    } else {
        for (const auto& [type, id] :
             {std::pair("separator", "-1"), std::pair("continuationSeparator", "0")}) {
            part.out.start("w:footnote");
            part.out.attribute("w:type", std::string_view(type));
            part.out.attribute("w:id", std::string_view(id));
            part.out.start("w:p");
            part.out.start("w:r");
            part.out.start("w:" + std::string(type));
            for (int i = 0; i < 4; ++i)
                part.out.end();
        }
    }
    const Ref<RunProps> newLook = lookOfNewNumbers(*document.document.styles);
    for (const StoryId id : document.notes()) {
        const Ref<Story> story = document.document.stories->find(id);
        if (!story)
            continue;
        part.out.start("w:footnote");
        part.out.attribute("w:id", document.idOfNote({id, false}));
        StoryWriter writer(part);
        if (!document.hasOwnMark(id))
            writer.setOwnMark("w:footnoteRef", story->numberLook ? story->numberLook : newLook);
        writer.write(story->blocks);
        part.out.end();
    }
    part.out.end();
    part.finish(wordType("footnotes"));
    main.relationshipTo(relationship, *name, false);
    return !old;
}

// ---- What is about the package ----

void removeSignatures(DocxWriting& document) {
    constexpr std::string_view signature = "digital-signature";
    std::vector<std::string> gone;
    for (const auto& [key, part] : document.package.parts())
        if (part.contentType.find(signature) != std::string::npos)
            gone.push_back(part.entry.name);
    const auto all = document.package.relationships("");
    std::vector<Relationship> rest;
    std::ranges::copy_if(all, std::back_inserter(rest), [&](const Relationship& each) {
        return each.type.find(signature) == std::string::npos;
    });
    if (gone.empty() && rest.size() == all.size())
        return;
    for (const std::string& name : gone)
        DocxWriting::check(document.package.removePart(name));
    DocxWriting::check(document.package.setRelationships("", std::move(rest)));
    document.add(LossSeverity::Lost, LossCode::UnknownElement, signature);
}

void removeUnused(DocxWriting& document) {
    if (document.isNew)
        return;
    const auto targetsOf = [](const OpcPackage& package) {
        std::set<std::string> result;
        const auto add = [&](std::string_view source) {
            for (const Relationship& each : package.relationships(source))
                if (const auto name = each.external ? std::nullopt : resolveTarget(source, each.target))
                    result.insert(partKey(*name).value_or(""));
        };
        add("");
        for (const auto& [key, part] : package.parts())
            add(part.entry.name);
        return result;
    };
    const std::set<std::string> before = targetsOf(*document.document.original);
    for (std::size_t round = 0; round < 2; ++round) { // the pictures of a header go after it
        const std::set<std::string> now = targetsOf(document.package);
        std::vector<std::string> gone;
        for (const auto& [key, part] : document.package.parts())
            if (before.contains(key) && !now.contains(key) &&
                (part.contentType.starts_with("image/") || part.contentType == wordType("header") ||
                 part.contentType == wordType("footer")))
                gone.push_back(part.entry.name);
        for (const std::string& name : gone)
            DocxWriting::check(document.package.removePart(name));
    }
}

} // namespace de
