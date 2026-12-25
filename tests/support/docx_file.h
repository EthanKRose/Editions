#pragma once

#include "io/docx/docx_importer.h"
#include "support/package.h"

#include <cstddef>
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

// A picture of one red pixel.
inline std::string pngFile() {
    constexpr std::string_view digits =
        "89504e470d0a1a0a0000000d4948445200000001000000010802000000907753de0000000c49444154789c63f8cfc0000003"
        "010100c9fe92ef0000000049454e44ae426082";
    const auto valueOf = [](char digit) { return digit <= '9' ? digit - '0' : digit - 'a' + 10; };
    std::string result;
    for (std::size_t i = 0; i < digits.size(); i += 2)
        result += static_cast<char>(valueOf(digits[i]) * 16 + valueOf(digits[i + 1]));
    return result;
}

inline DocxPart comments(std::string_view inside) {
    return wordPart("comments", "comments", rootOf("comments", inside));
}
inline DocxPart notes(std::string_view inside) {
    return wordPart("notes", "footnotes", rootOf("footnotes", inside));
}
// One of the parts beside the comments, in its own namespace with the prefix c.
inline DocxPart companion(std::string_view kind, std::string_view year, std::string_view root,
                          std::string_view uri, std::string_view inside) {
    return {
        std::string(kind),
        "http://schemas.microsoft.com/office/" + std::string(year) + "/relationships/" + std::string(kind),
        "word/" + std::string(kind) + ".xml", std::string(wordTypes) + std::string(kind) + "+xml",
        "<c:" + std::string(root) + " xmlns:x=\"urn:x\" xmlns:c=\"http://schemas.microsoft.com/office/word/" +
            std::string(uri) + "\">" + std::string(inside) + "</c:" + std::string(root) + ">"};
}
inline DocxPart extended(std::string_view inside) {
    return companion("commentsExtended", "2011", "commentsEx", "2012/wordml", inside);
}
inline DocxPart ids(std::string_view inside) {
    return companion("commentsIds", "2016/09", "commentsIds", "2016/wordml/cid", inside);
}
inline DocxPart extensible(std::string_view inside) {
    return companion("commentsExtensible", "2018/08", "commentsExtensible", "2018/wordml/cex", inside);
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
