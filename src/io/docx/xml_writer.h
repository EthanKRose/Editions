#pragma once

#include "core/model/opaque.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Writes one XML part from its beginning to its end, in UTF-8 and without spaces of its own. The caller opens
// and closes elements in pairs, as assertions check, and gives names that are valid. A character that XML
// forbids becomes U+FFFD.
class XmlWriter {
public:
    XmlWriter(); // with the declaration of XML

    void start(std::string_view name); // as it is to be written, such as w:p
    void end();                        // closes the element opened last
    // For the element opened last, before anything is in it. A declaration of a namespace is one too.
    void attribute(std::string_view name, std::string_view value);
    void attribute(std::string_view name, std::u16string_view value);
    void text(std::string_view text);
    void text(std::u16string_view text);
    // One element as XmlElement::xml() gave it. Declares in it those of its namespaces() that are not in
    // force here. Content in no namespace needs a place where no default one is in force.
    void raw(std::string_view xml, std::span<const NamespaceBinding> namespaces);

    // All that was written. Everything must be closed, and the writer is done.
    std::string finish();

private:
    struct Declaration {
        std::size_t depth = 0;
        NamespaceBinding binding;
    };

    void closeTag();

    std::string xml_;
    std::vector<std::string> open_;
    std::vector<Declaration> declarations_; // in force, the innermost last
    bool isTagOpen_ = false;                // its > is not written yet
};

} // namespace de
