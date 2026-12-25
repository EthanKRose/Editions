#pragma once

#include "support/zip.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// The files of a small .docx for tests of the package. The parts are not meant to be a valid document.

inline constexpr std::string_view mainType =
    "application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml";
inline constexpr std::string_view officeRelationships =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships/";

inline std::string typesPart(std::string_view type = mainType, std::string_view more = "") {
    return R"(<?xml version="1.0" encoding="UTF-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/><Default Extension="PNG" ContentType="image/png"/><Override PartName="/word/document.xml" ContentType=")" +
           std::string(type) + R"("/>)" + std::string(more) + "</Types>";
}

// Each is the inside of a Relationship element.
inline std::string relationshipsPart(const std::vector<std::string>& relationships) {
    std::string xml =
        R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)";
    for (const std::string& relationship : relationships)
        xml += "<Relationship " + relationship + "/>";
    return xml + "</Relationships>";
}

// The type is one of Office, or a whole address.
inline std::string relationshipTo(std::string_view id, std::string_view type, std::string_view target) {
    const std::string_view start = type.starts_with("http") ? "" : officeRelationships;
    return "Id=\"" + std::string(id) + "\" Type=\"" + std::string(start) + std::string(type) +
           "\" Target=\"" + std::string(target) + "\"";
}

inline std::vector<RawEntry> smallPackage() {
    return {
        {"[Content_Types].xml", typesPart()},
        {"_rels/.rels", relationshipsPart({relationshipTo("rId1", "officeDocument", "word/document.xml")})},
        {"word/document.xml", "<document>text</document>"},
        {"word/_rels/document.xml.rels",
         relationshipsPart({relationshipTo("rId1", "image", "media/image1.png"),
                            relationshipTo("rId7", "hyperlink", "https://example.com/?a=1&amp;b") +
                                " TargetMode=\"External\""})},
        {"word/media/image1.png", std::string("\x89PNG\0 not really", 16)},
        {"custom/unknown.bin", std::string("\0\1\2", 3)}};
}

inline RawEntry& entryNamed(std::vector<RawEntry>& entries, std::string_view name) {
    return *std::ranges::find(entries, name, &RawEntry::name);
}
