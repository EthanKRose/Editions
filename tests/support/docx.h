#pragma once

#include "core/model/validate.h"
#include "io/base/unicode.h"
#include "io/docx/docx_importer.h"
#include "io/docx/opc_package.h"
#include "support/build.h"
#include "support/package.h"
#include "support/xml.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Small .docx files from short XML, and what the importer makes of them:
//
//     read(docx("<w:p><w:r><w:t>Hello</w:t></w:r></w:p>", {styles("<w:style .../>")}))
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

inline Result<ImportResult> tryRead(std::string_view file, const Limits& limits = {},
                                    const CancelToken& cancel = {}) {
    MemorySource source(bytesOf(file));
    return DocxImporter().read(source, limits, cancel);
}

// The file must open and give a valid document.
inline ImportResult read(std::string_view file, const Limits& limits = {}) {
    auto result = tryRead(file, limits);
    INFO((result.ok() ? std::string() : result.error().message + ": " + result.error().context));
    REQUIRE(result.ok());
    const std::vector<Violation> violations = validate(result.value().document);
    INFO((violations.empty() ? std::string() : violations.front().message));
    REQUIRE(violations.empty());
    return std::move(result).value();
}

inline std::string errorOf(std::string_view file, const Limits& limits = {}) {
    const auto result = tryRead(file, limits);
    return result.ok() ? "" : result.error().message;
}

// One line for each item, such as "Lost UnknownElement w:x (2)".
inline std::vector<std::string> linesOf(const LossReport& report) {
    std::vector<std::string> lines;
    for (const LossItem& item : report.items) {
        std::string line = item.severity == LossSeverity::Preserved      ? "Preserved"
                           : item.severity == LossSeverity::Approximated ? "Approximated"
                                                                         : "Lost";
        switch (item.code) {
        case LossCode::UnknownElement:
            line += " UnknownElement ";
            break;
        case LossCode::DamagedPart:
            line += " DamagedPart ";
            break;
        case LossCode::More:
            line += " More ";
            break;
        case LossCode::OutOfRange:
            line += " OutOfRange ";
            break;
        case LossCode::UnsupportedValue:
            line += " UnsupportedValue ";
            break;
        case LossCode::Repeated:
            line += " Repeated ";
            break;
        case LossCode::Repaired:
            line += " Repaired ";
            break;
        case LossCode::LinkedPicture:
            line += " LinkedPicture ";
            break;
        case LossCode::MissingTarget:
            line += " MissingTarget ";
            break;
        }
        line += toUtf8(item.detail);
        if (item.count != 1)
            line += " (" + std::to_string(item.count) + ")";
        lines.push_back(std::move(line));
    }
    return lines;
}

using Lines = std::vector<std::string>;

inline const Paragraph& paragraphAt(const ImportResult& result, std::size_t index) {
    return get<Paragraph>(body(result.document), index);
}

// The kept XML, or the kept values, of properties, one line each.
inline Lines keptIn(const UnknownProps& unknown) {
    Lines lines;
    for (const OpaqueXml& element : unknown.elements)
        lines.push_back(element.xml);
    for (const UnknownAttribute& attribute : unknown.attributes)
        lines.push_back(attribute.element + " " + attribute.name + "=" + attribute.value);
    return lines;
}

} // namespace de::test
