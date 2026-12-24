#include "io/base/unicode.h"
#include "io/docx/xml_text.h"
#include "io/docx/xml_tree.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace de {

namespace {

// How much is checked between two looks at the token.
constexpr std::size_t cancelInterval = std::size_t{1} << 16U;

// Whether a DOCTYPE stands where one is allowed, before the first element.
bool hasDoctype(std::string_view text) {
    while (true) {
        text.remove_prefix(std::min(text.find_first_not_of(" \t\r\n"), text.size()));
        const std::string_view end = text.starts_with("<?") ? "?>" : text.starts_with("<!--") ? "-->" : "";
        if (end.empty())
            return text.starts_with("<!");
        const std::size_t at = text.find(end, 2);
        if (at == std::string_view::npos)
            return false; // damaged, as the parser will find
        text.remove_prefix(at + end.size());
    }
}

// Whether a reference such as &#x1F; at the start of the text is to a character that XML does not have.
// pugixml writes whatever it is, and a zero ends the text there without a word.
bool isBadReference(std::string_view text) {
    const bool isHex = text.starts_with("&#x");
    const std::size_t begin = isHex ? 3 : 2;
    std::size_t at = begin;
    std::uint32_t value = 0;
    for (; at < text.size(); ++at) {
        const char c = text[at];
        const char lower = static_cast<char>(static_cast<unsigned char>(c) | 0x20U);
        std::uint32_t digit = 0;
        if (c >= '0' && c <= '9')
            digit = static_cast<std::uint32_t>(c - '0');
        else if (isHex && lower >= 'a' && lower <= 'f')
            digit = static_cast<std::uint32_t>(lower - 'a' + 10);
        else
            break;
        value = std::min<std::uint32_t>(value * (isHex ? 16 : 10) + digit, 0x110000); // no overflow
    }
    return at > begin && at < text.size() && text[at] == ';' && !isXmlCharacter(value);
}

bool hasDuplicates(const std::vector<std::string_view>& names, std::vector<std::string_view>& sorted) {
    if (names.size() < 8) {
        for (auto name = names.begin(); name != names.end(); ++name)
            if (std::find(names.begin(), name, *name) != name)
                return true;
        return false;
    }
    sorted = names;
    std::ranges::sort(sorted);
    return std::ranges::adjacent_find(sorted) != sorted.end();
}

bool isWellNamed(std::string_view name) {
    const std::size_t colon = name.find(':');
    return colon == std::string_view::npos || (colon > 0 && colon + 1 < name.size());
}

// Checks elements one by one, each after those around it.
class TreeCheck {
public:
    TreeCheck(XmlTree& tree, const Limits& limits) : tree_(tree), limits_(limits) {}

    // The scope for what is in the element.
    Result<const XmlScope*> enter(pugi::xml_node element, const XmlScope* around) {
        names_.clear();
        XmlScope own;
        for (const pugi::xml_attribute attribute : element.attributes()) {
            const std::string_view name = attribute.name();
            const std::string_view uri = attribute.value();
            names_.push_back(name);
            std::string_view prefix;
            if (!isDeclaration(name, prefix))
                continue;
            if (uri.empty() && !prefix.empty())
                return damagedXml();
            own.bindings.emplace_back(prefix, uri);
        }
        if (!own.bindings.empty()) {
            own.around = around;
            own.inForce = around->inForce + own.bindings.size();
            if (own.inForce > limits_.xmlNamespaces)
                return tooMany("XML namespaces in force", limits_.xmlNamespaces);
            around = &(tree_.scopes[element.internal_object()] = std::move(own));
        }
        const std::string_view elementName = element.name();
        const std::string_view elementPrefix = splitName(elementName).first;
        if (hasDuplicates(names_, sorted_) || !isWellNamed(elementName) ||
            (!elementPrefix.empty() && findUri(around, elementPrefix) == nullptr))
            return damagedXml();
        for (const std::string_view name : names_) {
            std::string_view declared;
            const std::string_view prefix = splitName(name).first;
            if (!isWellNamed(name) ||
                (!prefix.empty() && !isDeclaration(name, declared) && findUri(around, prefix) == nullptr))
                return damagedXml();
        }
        return around;
    }

private:
    XmlTree& tree_;
    const Limits& limits_;
    std::vector<std::string_view> names_, sorted_; // kept for their memory
};

} // namespace

Error damagedXml() { return {ErrorCode::InvalidArgument, "the XML is damaged", {}}; }

Result<void> checkText(std::string_view text, const Limits& limits, const CancelToken& cancel) {
    if (hasDoctype(text))
        return Error{ErrorCode::InvalidArgument, "the file has a DOCTYPE, which Editions does not open", {}};
    std::size_t elements = 0;
    std::size_t nextLook = 0;
    for (std::size_t at = 0; at < text.size();) {
        if (at >= nextLook) {
            if (cancel.stop_requested())
                return cancelledError();
            nextLook = at + cancelInterval;
        }
        const Utf8Character next = utf8At(text, at);
        if (!next.valid || !isXmlCharacter(next.value))
            return damagedXml();
        // Each could be an element. Counted before the parser needs memory for them; what looks like one in a
        // comment or CDATA counts too.
        if (next.value == U'<' && at + 1 < text.size() &&
            std::string_view("/!?").find(text[at + 1]) == std::string_view::npos &&
            ++elements > limits.xmlElements)
            return tooMany("XML elements of a part", limits.xmlElements);
        if (next.value == U'&' && text.substr(at, 2) == "&#" && isBadReference(text.substr(at)))
            return damagedXml();
        at += next.length;
    }
    return {};
}

Result<void> checkTree(XmlTree& tree, const Limits& limits, const CancelToken& cancel) {
    // pugixml takes several elements side by side, and a DOCTYPE after them.
    const pugi::xml_node root = elementFrom(tree.document.first_child());
    if (!root || elementFrom(root.next_sibling()))
        return damagedXml();
    for (const pugi::xml_node node : tree.document.children())
        if (node.type() == pugi::node_doctype)
            return damagedXml();

    TreeCheck check(tree, limits);
    std::vector<const XmlScope*> scopes{
        &tree.outside}; // one for each level above the element, and the outside
    std::size_t visited = 0;
    for (pugi::xml_node element = root; element;) {
        if (++visited % cancelInterval == 0 && cancel.stop_requested())
            return cancelledError();
        if (scopes.size() > limits.xmlDepth)
            return tooMany("levels of XML", limits.xmlDepth);
        const auto scope = check.enter(element, scopes.back());
        if (!scope)
            return scope.error();
        pugi::xml_node next = elementFrom(element.first_child());
        if (next) {
            scopes.push_back(scope.value());
        } else {
            while (element != root && !(next = elementFrom(element.next_sibling()))) {
                element = element.parent();
                scopes.pop_back();
            }
        }
        element = next;
    }
    return {};
}

} // namespace de
