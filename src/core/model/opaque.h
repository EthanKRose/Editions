#pragma once

#include <string>
#include <vector>

namespace de {

// Content of a .docx file that Editions keeps but does not understand (SPEC 8.4). Plain values.
// XML and names from it are UTF-8; text for the user is UTF-16.

struct NamespaceBinding {
    std::string prefix, uri;

    friend bool operator==(const NamespaceBinding&, const NamespaceBinding&) = default;
};

// One r:* attribute, resolved when imported, because a relationship ID is valid in one part only.
struct RelationshipRef {
    std::string attribute, originalId, type, target;
    bool external = false;

    friend bool operator==(const RelationshipRef&, const RelationshipRef&) = default;
};

struct OpaqueXml {
    std::string xml;
    std::vector<NamespaceBinding> namespaces;
    std::vector<RelationshipRef> relationships;
    std::u16string label; // what the user sees, such as "Chart"
    // For display and search. Around content: the text that it had in the file, if a change of that matters.
    std::u16string plainText;

    friend bool operator==(const OpaqueXml&, const OpaqueXml&) = default;
};

// An unknown attribute of a known element, such as w:asciiTheme on w:rFonts. `element` is the path from the
// owner's element, with a position and a number where names repeat, such as w:tabs/w:tab[2 of 3]; empty for
// the owner itself.
struct UnknownAttribute {
    std::string element, name, value;
    std::string namespaceUri; // of the attribute's prefix

    friend bool operator==(const UnknownAttribute&, const UnknownAttribute&) = default;
};

// What a property element held besides the fields of its struct, in file order.
struct UnknownProps {
    std::vector<OpaqueXml> elements;
    std::vector<UnknownAttribute> attributes;

    friend bool operator==(const UnknownProps&, const UnknownProps&) = default;
};

} // namespace de
