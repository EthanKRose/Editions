#pragma once

#include "core/base/result.h"
#include "io/docx/xml.h"

#include <pugixml.hpp>

#include <bit>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace de {

// Internal to the reader of XML (xml.cpp, xml_check.cpp), and the only header that names pugixml.

// What one element declares. Prefixes and names are views into the tree.
struct XmlScope {
    const XmlScope* around = nullptr;
    std::vector<std::pair<std::string_view, std::string_view>> bindings; // prefix and URI
    std::size_t inForce = 0; // this and all around it, for the limit
};

// Owns the text that pugixml parsed in place, and with it everything that views point to.
struct XmlTree {
    std::string text;
    std::vector<NamespaceBinding> outsideBindings;
    XmlScope outside;
    pugi::xml_document document;
    std::unordered_map<const void*, XmlScope> scopes; // of elements that declare something
};

// The node if it is an element, or the first one after it.
pugi::xml_node elementFrom(pugi::xml_node node);
// The URI of a prefix, from the scope outwards up to but not including `end`. Null: not declared there.
const std::string_view* findUri(const XmlScope* scope, std::string_view prefix,
                                const XmlScope* end = nullptr);
// The part before the colon, empty if there is none, and the part after it.
std::pair<std::string_view, std::string_view> splitName(std::string_view name);
// Whether the attribute declares a namespace. If so, sets the prefix, which is empty for the default one.
bool isDeclaration(std::string_view attribute, std::string_view& prefix);

Error damagedXml();
// Whether the encoding that the text of a part declares, if any, is the one it had: UTF-16 in this order of
// bytes, or UTF-8 without one.
Result<void> checkEncoding(std::string_view text, std::optional<std::endian> utf16);
// What is left to check once the text is in UTF-8 (`checkText`), and what the tolerant pugixml lets pass or
// never sees (`checkTree`), which also finds the namespaces. Neither is recursive.
Result<void> checkText(std::string_view text, const Limits& limits, const CancelToken& cancel);
Result<void> checkTree(XmlTree& tree, const Limits& limits, const CancelToken& cancel);

} // namespace de
