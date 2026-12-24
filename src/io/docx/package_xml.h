#pragma once

#include "core/base/result.h"
#include "io/docx/opc_package.h"
#include "io/docx/xml.h"

#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace de {

// Internal to OpcPackage: the two kinds of XML that describe a package.

// Pairs of an extension or a name of a part, as written, and its content type.
struct ContentTypes {
    std::vector<std::pair<std::string, std::string>> defaults, overrides;
};
Result<ContentTypes> contentTypesOf(const XmlDocument& document);
std::vector<std::byte> contentTypesXml(const ContentTypes& types);

// Fails if a relationship lacks its ID, type or target.
Result<std::vector<Relationship>> relationshipsOf(const XmlDocument& document);
std::vector<std::byte> relationshipsXml(std::span<const Relationship> relationships);

} // namespace de
