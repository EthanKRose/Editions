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

constexpr std::string_view whiteSpace = " \t\r\n";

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

bool hasBadReference(std::string_view text) {
    for (std::size_t at = text.find("&#"); at != std::string_view::npos; at = text.find("&#", at + 2))
        if (isBadReference(text.substr(at)))
            return true;
    return false;
}

// Behind the first `mark` from `from` on; npos if there is none.
std::size_t behind(std::string_view text, std::string_view mark, std::size_t from) {
    const std::size_t at = text.find(mark, from);
    return at == std::string_view::npos ? at : at + mark.size();
}

// Behind the > that ends the tag at the start of the text. One in quotes does not. Adds the number of
// attributes, each of which has one value in quotes.
std::size_t behindTag(std::string_view text, std::size_t& attributes) {
    std::size_t at = 1;
    while (true) {
        at = text.find_first_of(">\"'", at);
        if (at == std::string_view::npos || text[at] == '>')
            return at == std::string_view::npos ? at : at + 1;
        at = behind(text, text.substr(at, 1), at + 1);
        ++attributes;
    }
}

// Goes over the markup once, before the parser takes memory for it. What it does not see in damaged XML makes
// the parser stop at the same place.
Result<void> checkMarkup(std::string_view text, const Limits& limits, const CancelToken& cancel) {
    std::size_t nodes = 0, depth = 0;
    bool hasRoot = false;
    std::size_t end = 0;
    for (std::size_t round = 0; !text.empty(); ++round, text.remove_prefix(end)) {
        if (round % cancelInterval == 0 && cancel.stop_requested())
            return cancelledError();
        bool isNode = true;
        if (text.front() != '<') {
            end = std::min(text.find('<'), text.size());
            const std::string_view piece = text.substr(0, end);
            isNode = depth > 0;
            if (isNode ? hasBadReference(piece)
                       : piece.find_first_not_of(whiteSpace) != std::string_view::npos)
                return damagedXml();
        } else if (text.starts_with("<!--")) {
            end = behind(text, "-->", 4);
        } else if (text.starts_with("<![CDATA[") && depth > 0) {
            end = behind(text, "]]>", 9);
        } else if (text.starts_with("<?")) {
            end = behind(text, "?>", 2);
            isNode = round > 0 || !text.starts_with("<?xml"); // the declaration of XML
        } else if (text.starts_with("<!DOCTYPE")) {
            return Error{
                ErrorCode::InvalidArgument, "the file has a DOCTYPE, which Editions does not open", {}};
        } else if (text.starts_with("</") && depth > 0) {
            --depth;
            isNode = false;
            end = behind(text, ">", 2);
        } else {
            const bool isStart =
                text.size() > 1 && text[1] != '!' && text[1] != '/' && (depth > 0 || !hasRoot);
            end = isStart ? behindTag(text, nodes) : std::string_view::npos;
            hasRoot = true;
            if (end != std::string_view::npos && hasBadReference(text.substr(0, end)))
                return damagedXml();
            if (end != std::string_view::npos && text[end - 2] != '/')
                ++depth;
        }
        if (end == std::string_view::npos)
            return damagedXml();
        if (isNode && ++nodes > limits.xmlNodes)
            return tooMany("XML nodes of a part", limits.xmlNodes);
    }
    return {};
}

bool hasDuplicates(std::vector<std::string_view>& names) { // may change their order
    if (names.size() < 8) {
        for (auto name = names.begin(); name != names.end(); ++name)
            if (std::find(names.begin(), name, *name) != name)
                return true;
        return false;
    }
    std::ranges::sort(names);
    return std::ranges::adjacent_find(names) != names.end();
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
        if (hasDuplicates(names_) || !isWellNamed(elementName) ||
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
    std::vector<std::string_view> names_; // kept for its memory
};

} // namespace

Error damagedXml() { return {ErrorCode::InvalidArgument, "the XML is damaged", {}}; }

Result<void> checkEncoding(std::string_view text, std::optional<std::endian> utf16) {
    constexpr std::string_view start = "<?xml";
    if (!text.starts_with(start) || text.size() == start.size() ||
        whiteSpace.find(text[start.size()]) == std::string_view::npos)
        return {};
    const auto skipSpace = [&] {
        text.remove_prefix(std::min(text.find_first_not_of(whiteSpace), text.size()));
    };
    text = text.substr(start.size(), std::min(text.find("?>"), text.size()) - start.size());
    std::string encoding;
    bool isDeclared = false;
    for (skipSpace(); !text.empty(); skipSpace()) { // name = "value", with spaces wherever they please
        const std::string_view name = text.substr(0, text.find_first_of(" \t\r\n="));
        text.remove_prefix(name.size());
        skipSpace();
        if (!text.starts_with('='))
            return damagedXml();
        text.remove_prefix(1);
        skipSpace();
        const std::size_t end = text.empty() ? text.npos : text.find(text.front(), 1);
        if (end == std::string_view::npos || (text.front() != '"' && text.front() != '\''))
            return damagedXml();
        if (name == "encoding") {
            encoding = text.substr(1, end - 1);
            isDeclared = true;
        }
        text.remove_prefix(end + 1);
    }
    std::ranges::transform(encoding, encoding.begin(),
                           [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; });
    if (!isDeclared || (utf16 ? encoding == "UTF-16" : encoding == "UTF-8") ||
        (!utf16 && (encoding == "US-ASCII" || encoding == "ASCII")) || // a part of UTF-8
        (utf16 == std::endian::little && encoding == "UTF-16LE") ||
        (utf16 == std::endian::big && encoding == "UTF-16BE"))
        return {};
    if (encoding == "UTF-8" || encoding == "UTF-16" || encoding == "UTF-16LE" || encoding == "UTF-16BE")
        return damagedXml();
    return Error{ErrorCode::InvalidArgument, "the XML is in an encoding that Editions does not read", {}};
}

Result<void> checkText(std::string_view text, const Limits& limits, const CancelToken& cancel) {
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
        at += next.length;
    }
    return checkMarkup(text, limits, cancel);
}

Result<void> checkTree(XmlTree& tree, const Limits& limits, const CancelToken& cancel) {
    const pugi::xml_node root = elementFrom(tree.document.first_child());
    if (!root)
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
