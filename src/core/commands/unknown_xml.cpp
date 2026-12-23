#include "core/commands/unknown_xml.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace de {

namespace {

// Such as w:id, w14:paraId, w:rsidR and w:divId.
bool namesIdentity(std::string_view name) {
    const std::string_view local = localName(name);
    return local == "id" || local.ends_with("Id") || local.ends_with("ID") || local.starts_with("rsid") ||
           namesPerson(name);
}

} // namespace

std::string_view localName(std::string_view name) { return name.substr(name.find(':') + 1); }

std::string_view elementName(std::string_view xml) {
    const std::size_t start = xml.find('<') + 1;
    return xml.substr(start, xml.find_first_of(" \t\r\n/>", start) - start);
}

bool namesPerson(std::string_view attribute) {
    constexpr std::array<std::string_view, 3> names{"author", "initials", "userId"};
    return std::ranges::find(names, localName(attribute)) != names.end();
}

bool holdsTextOr(std::string_view xml, const std::function<bool(std::string_view)>& isWanted) {
    constexpr std::string_view spaces = " \t\r\n";
    char quote = 0;
    bool isInTag = false;
    std::string_view name; // of the attribute
    for (std::size_t i = 0; i < xml.size(); ++i) {
        const char c = xml[i];
        const bool isSpace = spaces.find(c) != std::string_view::npos;
        if (quote != 0) {
            quote = c == quote ? '\0' : quote;
        } else if (!isInTag) {
            if (c != '<' && !isSpace)
                return true;
            isInTag = c == '<';
            name = {};
            if (isInTag && i + 1 < xml.size() && (xml[i + 1] == '!' || xml[i + 1] == '?'))
                return true;
        } else if (c == '"' || c == '\'') {
            quote = c;
            name = {};
        } else if (c == '=') {
            if (isWanted(name))
                return true;
        } else if (c == '>') {
            isInTag = false;
        } else if (!isSpace) { // a name goes on, or starts after a space
            const bool goesOn = !name.empty() && name.data() + name.size() == xml.data() + i;
            name = xml.substr(goesOn ? i - name.size() : i, goesOn ? name.size() + 1 : 1);
        }
    }
    return false;
}

void removeIdentity(UnknownProps& unknown) {
    std::erase_if(unknown.elements, [](const OpaqueXml& element) {
        return !element.relationships.empty() || !element.plainText.empty() ||
               namesIdentity(elementName(element.xml)) || holdsTextOr(element.xml, namesIdentity);
    });
    std::erase_if(unknown.attributes,
                  [](const UnknownAttribute& attribute) { return namesIdentity(attribute.name); });
}

} // namespace de
