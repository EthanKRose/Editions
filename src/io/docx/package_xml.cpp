#include "io/docx/package_xml.h"

#include "io/docx/xml_writer.h"

#include <algorithm>
#include <optional>

namespace de {

namespace {

constexpr std::string_view typesUri = "http://schemas.openxmlformats.org/package/2006/content-types";
constexpr std::string_view relationshipsUri = "http://schemas.openxmlformats.org/package/2006/relationships";

Error damagedDescription() { return {ErrorCode::InvalidArgument, "the XML is damaged", {}}; }

std::vector<std::byte> bytesOfText(const std::string& text) {
    const auto bytes = std::as_bytes(std::span(text));
    return {bytes.begin(), bytes.end()};
}

} // namespace

Result<ContentTypes> contentTypesOf(const XmlDocument& document) {
    if (!document.root().is(typesUri, "Types"))
        return damagedDescription();
    ContentTypes types;
    for (XmlElement child = document.root().firstChild(); child; child = child.next()) {
        const bool isDefault = child.is(typesUri, "Default");
        if (!isDefault && !child.is(typesUri, "Override"))
            continue;
        const auto key = child.attribute("", isDefault ? "Extension" : "PartName");
        const auto type = child.attribute("", "ContentType");
        if (!key || !type)
            return damagedDescription();
        (isDefault ? types.defaults : types.overrides).emplace_back(*key, *type);
    }
    return types;
}

std::vector<std::byte> contentTypesXml(const ContentTypes& types) {
    XmlWriter writer;
    writer.start("Types");
    writer.attribute("xmlns", typesUri);
    for (const auto& [extension, type] : types.defaults) {
        writer.start("Default");
        writer.attribute("Extension", extension);
        writer.attribute("ContentType", type);
        writer.end();
    }
    for (const auto& [name, type] : types.overrides) {
        writer.start("Override");
        writer.attribute("PartName", "/" + name);
        writer.attribute("ContentType", type);
        writer.end();
    }
    writer.end();
    return bytesOfText(writer.finish());
}

Result<std::vector<Relationship>> relationshipsOf(const XmlDocument& document) {
    if (!document.root().is(relationshipsUri, "Relationships"))
        return damagedDescription();
    std::vector<Relationship> relationships;
    for (XmlElement child = document.root().firstChild(); child; child = child.next()) {
        if (!child.is(relationshipsUri, "Relationship"))
            continue;
        const auto id = child.attribute("", "Id"), type = child.attribute("", "Type"),
                   target = child.attribute("", "Target");
        if (!id || !type || !target)
            return damagedDescription();
        relationships.push_back({std::string(*id), std::string(*type), std::string(*target),
                                 child.attribute("", "TargetMode") == "External"});
    }
    return relationships;
}

std::vector<std::byte> relationshipsXml(std::span<const Relationship> relationships) {
    XmlWriter writer;
    writer.start("Relationships");
    writer.attribute("xmlns", relationshipsUri);
    for (const Relationship& relationship : relationships) {
        writer.start("Relationship");
        writer.attribute("Id", relationship.id);
        writer.attribute("Type", relationship.type);
        writer.attribute("Target", relationship.target);
        if (relationship.external)
            writer.attribute("TargetMode", "External");
        writer.end();
    }
    writer.end();
    return bytesOfText(writer.finish());
}

} // namespace de
