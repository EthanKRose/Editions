#pragma once

#include "core/base/result.h"
#include "core/model/opaque.h"
#include "io/base/cancel_token.h"
#include "io/base/limits.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace de {

struct XmlScope; // the namespace declarations of one element
struct XmlTree;  // the parsed part

// One attribute, other than a declaration of a namespace. Valid as long as its document is not changed.
struct XmlAttribute {
    std::string_view name;         // as written, such as w:val
    std::string_view localName;    // val
    std::string_view namespaceUri; // empty without a prefix
    std::string_view value;        // UTF-8
};

// Whether a part with this text, in UTF-8, is within the size and the number of nodes that parse() takes.
Result<void> checkWritten(std::string_view xml, const Limits& limits, const CancelToken& cancel);

// An element of an XmlDocument, or none. A small view that is cheap to copy; valid while the document lives.
// Only an element that exists may be asked for anything but its children. All text is UTF-8.
class XmlElement {
public:
    XmlElement() = default; // none
    explicit operator bool() const { return node_ != nullptr; }
    const void* id() const { return node_; } // of this one in its document, as long as it is not removed

    std::string_view name() const; // as written, such as w:p
    std::string_view localName() const;
    std::string_view namespaceUri() const; // empty if it is in none
    bool is(std::string_view namespaceUri, std::string_view localName) const;

    // Elements only, in the order of the file.
    XmlElement firstChild() const;
    XmlElement next() const;
    XmlElement child(std::string_view namespaceUri, std::string_view localName) const; // the first such one

    std::vector<XmlAttribute> attributes() const; // without the declarations
    // The namespaces that the element itself declares, in the order of the file. The default one has no
    // prefix, and no URI either where it ends.
    std::vector<NamespaceBinding> declarations() const;
    // An attribute without a prefix is in no namespace, whatever its element is in.
    std::optional<std::string_view> attribute(std::string_view namespaceUri,
                                              std::string_view localName) const;
    std::string text() const; // directly in it, not in its children

    // The element with all that is in it, comments included, as XML. It can lack declarations that it needs:
    // namespaces() has them, also those that only a list of prefixes such as mc:Ignorable names.
    std::string xml() const;
    std::vector<NamespaceBinding> namespaces() const;

    // For known content that keeps the XML it came with. A character that XML forbids becomes U+FFFD.
    // The name is as written, and no declaration of a namespace.
    void setAttribute(std::string_view name, std::string_view value) const;
    void removeAttribute(std::string_view namespaceUri, std::string_view localName) const;
    void setText(std::string_view text) const;    // in place of all that is in it
    void appendText(std::string_view text) const; // behind all that is in it
    void remove(const XmlElement& child) const;   // it and all in it, which must not be used any more

private:
    friend class XmlDocument;
    XmlElement(const XmlTree& tree, const XmlScope* outer, void* node);

    const XmlTree* tree_ = nullptr;
    const XmlScope* outer_ = nullptr; // what is in force around it
    const XmlScope* scope_ = nullptr; // and in it
    void* node_ = nullptr;            // of pugixml
};

// A parsed XML part of a package, and its owner. Nothing in it has more than `Limits::xmlDepth` levels, so
// code may go through it recursively.
class XmlDocument {
public:
    // Refuses XML that is damaged, has a DOCTYPE, or is above a limit. Reads UTF-8 and UTF-16 and no other
    // encoding. Loads nothing. May throw std::bad_alloc.
    static Result<XmlDocument> parse(std::span<const std::byte> bytes, const Limits& limits,
                                     const CancelToken& cancel = {});
    // What XmlElement::xml() gave, with its namespaces().
    static Result<XmlDocument> parseFragment(std::string_view xml, std::vector<NamespaceBinding> namespaces,
                                             const Limits& limits, const CancelToken& cancel = {});

    XmlDocument(XmlDocument&&) noexcept;
    XmlDocument& operator=(XmlDocument&&) noexcept;
    XmlDocument(const XmlDocument&) = delete;
    XmlDocument& operator=(const XmlDocument&) = delete;
    ~XmlDocument();

    XmlElement root() const; // always there

private:
    explicit XmlDocument(std::unique_ptr<XmlTree> tree);
    static Result<XmlDocument> parseText(std::string text, std::vector<NamespaceBinding> outside,
                                         const Limits& limits, const CancelToken& cancel);

    std::unique_ptr<XmlTree> tree_;
};

} // namespace de
