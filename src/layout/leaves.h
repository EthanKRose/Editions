#pragma once

#include "core/model/document.h"
#include "core/style/resolver.h"

#include <cstddef>
#include <vector>

namespace de {

// A block that holds no others: a paragraph or an opaque block. The document keeps it alive.
struct Leaf {
    const Ref<Paragraph>* paragraph = nullptr; // null: an opaque block
    const OpaqueBlock* opaque = nullptr;
    TablePlace place = {};
    std::size_t section = 0; // an index in Leaves::sections
    bool hasFields = false;

    BlockId id() const { return paragraph ? (*paragraph)->id : opaque->id; }
};

// All leaves of the body in reading order. This is how M2 shows tables: each cell below the one before it.
// Immutable once shared; use it only while the document or a copy of it lives.
struct Leaves {
    std::vector<Leaf> all;
    std::vector<Ref<SectionProps>> sections;

    Leaves() = default;
    explicit Leaves(const Document& document);
};

} // namespace de
