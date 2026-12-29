#include "io/docx/xml.h"

#include "io/base/unicode.h"
#include "io/docx/xml_text.h"
#include "io/docx/xml_tree.h"

#include <algorithm>
#include <cassert>
#include <new>
#include <utility>

namespace de {

namespace {

// Everything stays in the tree, because unknown content is written back as it was; spaces between elements
// too. checkText() has refused any DOCTYPE.
constexpr unsigned parseOptions =
    pugi::parse_default | pugi::parse_comments | pugi::parse_pi | pugi::parse_ws_pcdata;

constexpr std::string_view xmlUri = "http://www.w3.org/XML/1998/namespace";
constexpr std::string_view compatibilityUri = "http://schemas.openxmlformats.org/markup-compatibility/2006";
constexpr std::string_view schemaInstanceUri = "http://www.w3.org/2001/XMLSchema-instance";

class StringWriter : public pugi::xml_writer {
public:
    // pugixml escapes a carriage return in attributes but not in text, where a reader would make a line feed
    // of it. Nothing else can hold one: see useLineFeeds().
    void write(const void* data, std::size_t size) override {
        std::string_view rest(static_cast<const char*>(data), size);
        for (std::size_t at = rest.find('\r'); at != std::string_view::npos; at = rest.find('\r')) {
            text += rest.substr(0, at);
            text += "&#13;";
            rest.remove_prefix(at + 1);
        }
        text += rest;
    }
    std::string text;
};

// Every end of a line becomes a line feed, as XML asks for. What is a carriage return in the tree after that
// was written as a reference.
void useLineFeeds(std::string& text) {
    std::size_t end = std::min(text.find('\r'), text.size());
    for (std::size_t at = end; at < text.size(); ++at) {
        if (text[at] != '\r')
            text[end++] = text[at];
        else if (at + 1 == text.size() || text[at + 1] != '\n')
            text[end++] = '\n';
    }
    text.resize(end);
}

pugi::xml_node nodeOf(void* node) { return pugi::xml_node(static_cast<pugi::xml_node_struct*>(node)); }

std::string_view uriOf(const XmlScope* scope, std::string_view prefix) {
    const std::string_view* uri = findUri(scope, prefix);
    return uri == nullptr ? std::string_view{} : *uri;
}

// The text of a UTF-16 file, which starts with a byte order mark or with a < . Empty for any other file.
std::optional<std::endian> utf16Order(std::span<const std::byte> bytes) {
    if (bytes.size() < 2)
        return {};
    const unsigned first = std::to_integer<unsigned>(bytes[0]) << 8U | std::to_integer<unsigned>(bytes[1]);
    if (first == 0xFEFF || first == 0x003C)
        return std::endian::big;
    if (first == 0xFFFE || first == 0x3C00)
        return std::endian::little;
    return {};
}

bool hasLonelySurrogate(std::u16string_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        const bool isPair = text[i] >= 0xD800 && text[i] <= 0xDBFF && i + 1 < text.size() &&
                            text[i + 1] >= 0xDC00 && text[i + 1] <= 0xDFFF;
        if (isPair)
            ++i;
        else if (text[i] >= 0xD800 && text[i] <= 0xDFFF)
            return true;
    }
    return false;
}

} // namespace

pugi::xml_node elementFrom(pugi::xml_node node) {
    while (node && node.type() != pugi::node_element)
        node = node.next_sibling();
    return node;
}

const std::string_view* findUri(const XmlScope* scope, std::string_view prefix, const XmlScope* end) {
    static constexpr std::string_view builtIn = xmlUri;
    if (prefix == "xml")
        return &builtIn;
    for (; scope != end && scope != nullptr; scope = scope->around)
        for (const auto& binding : scope->bindings)
            if (binding.first == prefix)
                return &binding.second;
    return nullptr;
}

std::pair<std::string_view, std::string_view> splitName(std::string_view name) {
    const std::size_t colon = name.find(':');
    if (colon == std::string_view::npos)
        return {{}, name};
    return {name.substr(0, colon), name.substr(colon + 1)};
}

bool isDeclaration(std::string_view attribute, std::string_view& prefix) {
    if (attribute == "xmlns") {
        prefix = {};
        return true;
    }
    if (!attribute.starts_with("xmlns:"))
        return false;
    prefix = attribute.substr(6);
    return true;
}

XmlElement::XmlElement(const XmlTree& tree, const XmlScope* outer, void* node)
    : tree_(&tree), outer_(outer), scope_(outer), node_(node) {
    const auto own = tree.scopes.find(node);
    if (own != tree.scopes.end())
        scope_ = &own->second;
}

std::string_view XmlElement::name() const { return nodeOf(node_).name(); }

std::string_view XmlElement::localName() const { return splitName(name()).second; }

std::string_view XmlElement::namespaceUri() const { return uriOf(scope_, splitName(name()).first); }

bool XmlElement::is(std::string_view namespaceUri, std::string_view localName) const {
    return this->localName() == localName && this->namespaceUri() == namespaceUri;
}

XmlElement XmlElement::firstChild() const {
    const pugi::xml_node child = elementFrom(nodeOf(node_).first_child());
    return child ? XmlElement(*tree_, scope_, child.internal_object()) : XmlElement();
}

XmlElement XmlElement::next() const {
    const pugi::xml_node next = elementFrom(nodeOf(node_).next_sibling());
    return next ? XmlElement(*tree_, outer_, next.internal_object()) : XmlElement();
}

XmlElement XmlElement::child(std::string_view namespaceUri, std::string_view localName) const {
    XmlElement child = firstChild();
    while (child && !child.is(namespaceUri, localName))
        child = child.next();
    return child;
}

std::vector<XmlAttribute> XmlElement::attributes() const {
    std::vector<XmlAttribute> result;
    for (const pugi::xml_attribute attribute : nodeOf(node_).attributes()) {
        std::string_view declared;
        const std::string_view name = attribute.name();
        if (isDeclaration(name, declared))
            continue;
        const auto [prefix, localName] = splitName(name);
        result.push_back({name, localName, prefix.empty() ? std::string_view{} : uriOf(scope_, prefix),
                          attribute.value()});
    }
    return result;
}

std::vector<NamespaceBinding> XmlElement::declarations() const {
    std::vector<NamespaceBinding> result;
    if (scope_ != outer_)
        for (const auto& [prefix, uri] : scope_->bindings)
            result.push_back({std::string(prefix), std::string(uri)});
    return result;
}

namespace {

pugi::xml_attribute attributeOf(void* node, const XmlScope* scope, std::string_view namespaceUri,
                                std::string_view localName) {
    for (const pugi::xml_attribute attribute : nodeOf(node).attributes()) {
        std::string_view declared;
        const auto [prefix, local] = splitName(attribute.name());
        if (local == localName && !isDeclaration(attribute.name(), declared) &&
            (prefix.empty() ? namespaceUri.empty() : uriOf(scope, prefix) == namespaceUri))
            return attribute;
    }
    return {};
}

} // namespace

std::optional<std::string_view> XmlElement::attribute(std::string_view namespaceUri,
                                                      std::string_view localName) const {
    if (const pugi::xml_attribute found = attributeOf(node_, scope_, namespaceUri, localName))
        return found.value();
    return {};
}

std::string XmlElement::text() const {
    std::string text;
    for (const pugi::xml_node child : nodeOf(node_).children())
        if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata)
            text += child.value();
    return text;
}

std::string XmlElement::xml() const {
    StringWriter writer;
    nodeOf(node_).print(writer, "", pugi::format_raw | pugi::format_no_declaration, pugi::encoding_utf8);
    return std::move(writer.text);
}

std::vector<NamespaceBinding> XmlElement::namespaces() const {
    std::vector<NamespaceBinding> result;
    const auto need = [&](const XmlScope* scope, std::string_view prefix) {
        if (prefix == "xml" || findUri(scope, prefix, outer_) != nullptr)
            return;
        const std::string_view* uri = findUri(outer_, prefix);
        // An empty one is the default that ended there, which is as if there was none.
        if (uri != nullptr && !uri->empty() &&
            std::ranges::none_of(result,
                                 [&](const NamespaceBinding& known) { return known.prefix == prefix; }))
            result.push_back({std::string(prefix), std::string(*uri)});
    };
    const auto needOfList = [&](const XmlScope* scope, std::string_view list) {
        while (!list.empty()) {
            const std::size_t end = std::min(list.find_first_of(" \t\r\n"), list.size());
            const std::string_view name = list.substr(0, end);
            const std::string_view prefix = name.substr(0, name.find(':'));
            if (!prefix.empty())
                need(scope, prefix);
            list.remove_prefix(std::min(end + 1, list.size()));
        }
    };

    std::vector<XmlElement> path{*this}; // the element and those around it, which are at most xmlDepth
    while (!path.empty()) {
        const XmlElement element = path.back();
        const XmlScope* scope = element.scope_;
        need(scope, splitName(element.name()).first);
        const bool isCompatibility = element.namespaceUri() == compatibilityUri;
        for (const XmlAttribute& attribute : element.attributes()) {
            const std::string_view prefix = splitName(attribute.name).first;
            if (!prefix.empty())
                need(scope, prefix);
            const bool isList = attribute.namespaceUri == compatibilityUri ||
                                (isCompatibility && attribute.name == "Requires");
            const bool isTypeName = attribute.namespaceUri == schemaInstanceUri &&
                                    attribute.localName == "type" &&
                                    attribute.value.find(':') != std::string_view::npos;
            if (isList || isTypeName)
                needOfList(scope, attribute.value);
        }
        XmlElement next = element.firstChild();
        while (!next && !path.empty()) {
            if (path.size() > 1) // what follows the element itself does not belong to it
                next = path.back().next();
            path.pop_back();
        }
        if (next)
            path.push_back(next);
    }
    return result;
}

void XmlElement::setAttribute(std::string_view name, std::string_view value) const {
    assert(!name.starts_with("xmlns"));
    pugi::xml_node node = nodeOf(node_);
    const std::string key(name);
    pugi::xml_attribute attribute = node.attribute(key.c_str());
    if (!attribute)
        attribute = node.append_attribute(key.c_str());
    if (!attribute.set_value(legalXml(value).c_str()))
        throw std::bad_alloc();
}

void XmlElement::removeAttribute(std::string_view namespaceUri, std::string_view localName) const {
    nodeOf(node_).remove_attribute(attributeOf(node_, scope_, namespaceUri, localName));
}

void XmlElement::setText(std::string_view text) const {
    pugi::xml_node node = nodeOf(node_);
    node.remove_children();
    if (!node.append_child(pugi::node_pcdata).set_value(legalXml(text).c_str()))
        throw std::bad_alloc();
}

void XmlElement::appendText(std::string_view text) const {
    if (!nodeOf(node_).append_child(pugi::node_pcdata).set_value(legalXml(text).c_str()))
        throw std::bad_alloc();
}

void XmlElement::remove(const XmlElement& child) const {
    [[maybe_unused]] const bool isRemoved = nodeOf(node_).remove_child(nodeOf(child.node_));
    assert(isRemoved);
}

XmlDocument::XmlDocument(std::unique_ptr<XmlTree> tree) : tree_(std::move(tree)) {}
XmlDocument::XmlDocument(XmlDocument&&) noexcept = default;
XmlDocument& XmlDocument::operator=(XmlDocument&&) noexcept = default;
XmlDocument::~XmlDocument() = default;

XmlElement XmlDocument::root() const {
    return {*tree_, &tree_->outside, elementFrom(tree_->document.first_child()).internal_object()};
}

Result<XmlDocument> XmlDocument::parse(std::span<const std::byte> bytes, const Limits& limits,
                                       const CancelToken& cancel) {
    if (bytes.size() > limits.xmlPart)
        return tooLarge("an XML part", limits.xmlPart);
    std::string text;
    const auto order = utf16Order(bytes);
    if (order) {
        const std::u16string units = unitsOf(bytes, *order);
        if (hasLonelySurrogate(units) || units.size() * 2 != bytes.size())
            return damagedXml();
        text = toUtf8(units);
    } else {
        text.resize(bytes.size());
        std::ranges::transform(bytes, text.begin(), [](std::byte b) { return static_cast<char>(b); });
    }
    if (text.starts_with("\xEF\xBB\xBF"))
        text.erase(0, 3);
    if (const auto checked = checkEncoding(text, order); !checked)
        return checked.error();
    return parseText(std::move(text), {}, limits, cancel);
}

Result<void> checkWritten(std::string_view xml, const Limits& limits, const CancelToken& cancel) {
    if (xml.size() > limits.xmlPart)
        return tooLarge("an XML part", limits.xmlPart);
    return checkText(xml, limits, cancel);
}

Result<XmlDocument> XmlDocument::parseFragment(std::string_view xml, std::vector<NamespaceBinding> namespaces,
                                               const Limits& limits, const CancelToken& cancel) {
    if (xml.size() > limits.xmlPart)
        return tooLarge("an XML part", limits.xmlPart);
    return parseText(std::string(xml), std::move(namespaces), limits, cancel);
}

Result<XmlDocument> XmlDocument::parseText(std::string text, std::vector<NamespaceBinding> outside,
                                           const Limits& limits, const CancelToken& cancel) {
    useLineFeeds(text);
    if (const auto checked = checkText(text, limits, cancel); !checked)
        return checked.error();
    auto tree = std::make_unique<XmlTree>();
    tree->text = std::move(text);
    tree->outsideBindings = std::move(outside);
    for (const NamespaceBinding& binding : tree->outsideBindings)
        tree->outside.bindings.emplace_back(binding.prefix, binding.uri);
    tree->outside.inForce = tree->outsideBindings.size();

    const pugi::xml_parse_result parsed = tree->document.load_buffer_inplace(
        tree->text.data(), tree->text.size(), parseOptions, pugi::encoding_utf8);
    if (parsed.status == pugi::status_out_of_memory)
        throw std::bad_alloc();
    if (!parsed)
        return damagedXml();
    if (const auto checked = checkTree(*tree, limits, cancel); !checked)
        return checked.error();
    return XmlDocument(std::move(tree));
}

} // namespace de
