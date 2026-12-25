#pragma once

#include "io/docx/docx_importer.h"
#include "support/package.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Small .docx files from short XML. No test framework, so that fuzz targets can use it.
//
// The prefixes w, r, w14, wp, a, pic, m, mc and x (which means nothing to us) are declared everywhere.
namespace de::test {

inline constexpr std::string_view wordTypes =
    "application/vnd.openxmlformats-officedocument.wordprocessingml.";

inline std::string rootOf(std::string_view name, std::string_view inside) {
    return "<w:" + std::string(name) +
           R"( xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main")"
           R"( xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships")"
           R"( xmlns:w14="http://schemas.microsoft.com/office/word/2010/wordml")"
           R"( xmlns:wp="http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing")"
           R"( xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main")"
           R"( xmlns:pic="http://schemas.openxmlformats.org/drawingml/2006/picture")"
           R"( xmlns:m="http://schemas.openxmlformats.org/officeDocument/2006/math")"
           R"( xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:x="urn:x">)" +
           std::string(inside) + "</w:" + std::string(name) + ">";
}

// A part that the main one refers to by a relationship with the ID `id`.
struct DocxPart {
    std::string id, relationship, name, type, content;
};

inline DocxPart wordPart(const std::string& id, const std::string& relationship, std::string content) {
    return {id, relationship, "word/" + id + ".xml", std::string(wordTypes) + relationship + "+xml",
            std::move(content)};
}
inline DocxPart styles(std::string_view inside) {
    return wordPart("styles", "styles", rootOf("styles", inside));
}
inline DocxPart numbering(std::string_view inside) {
    return wordPart("numbering", "numbering", rootOf("numbering", inside));
}
inline DocxPart settings(std::string_view inside) {
    return wordPart("settings", "settings", rootOf("settings", inside));
}
inline DocxPart headerPart(const std::string& id, std::string_view inside) {
    return wordPart(id, "header", rootOf("hdr", inside));
}
inline DocxPart footerPart(const std::string& id, std::string_view inside) {
    return wordPart(id, "footer", rootOf("ftr", inside));
}
inline DocxPart media(const std::string& id, std::string content) {
    return {id, "image", "word/media/" + id + ".png", "image/png", std::move(content)};
}

// `main` is the whole main part. `more` are further relationships of it, as relationshipTo() gives them.
inline std::vector<RawEntry> entriesOf(std::string main, const std::vector<DocxPart>& parts,
                                       std::vector<std::string> more = {}, std::string_view type = mainType) {
    std::string types;
    std::vector<RawEntry> entries;
    for (const DocxPart& part : parts) {
        more.push_back(relationshipTo(part.id, part.relationship, "/" + part.name));
        types += "<Override PartName=\"/" + part.name + "\" ContentType=\"" + part.type + "\"/>";
        entries.push_back({part.name, part.content});
    }
    entries.insert(
        entries.begin(),
        {{"[Content_Types].xml", typesPart(type, types)},
         {"_rels/.rels", relationshipsPart({relationshipTo("rId1", "officeDocument", "word/document.xml")})},
         {"word/document.xml", std::move(main)},
         {"word/_rels/document.xml.rels", relationshipsPart(more)}});
    return entries;
}

inline std::string docx(std::string_view body, const std::vector<DocxPart>& parts = {},
                        std::vector<std::string> more = {}) {
    return zipOf(
        entriesOf(rootOf("document", "<w:body>" + std::string(body) + "</w:body>"), parts, std::move(more)));
}

} // namespace de::test
