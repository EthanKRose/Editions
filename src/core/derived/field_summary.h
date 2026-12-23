#pragma once

#include "core/model/block_list.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"
#include "core/style/resolver.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace de {

// Internal to src/core: what computeFieldValues() needs to know of a document, one piece for each chunk of a
// story, so that an edit costs one new piece.

// A Seq or Ref that is not deleted.
struct FieldUse {
    std::uint32_t offset = 0;
    Ref<Field> field;
    bool isSeq = false;
    bool isSupported = true; // else it has no value; a Seq counts all the same
    std::u16string name;     // of the bookmark, or of the sequence in lower case

    // Seq
    std::optional<std::uint32_t> reset;
    bool isRepeat = false, isHidden = false, isLowerCase = false;
    NumberFormat format = NumberFormat::Decimal;

    // Ref
    enum class Number : std::uint8_t { None, Own, Relative, Full };
    Number number = Number::None;
};

struct FieldSummary {
    struct Place {
        const Paragraph* paragraph = nullptr; // the chunk keeps it alive
        bool isDeleted = false;               // in a row or cell that is marked so
        std::size_t firstUse = 0, lastUse = 0;
        std::size_t firstObject = 0, lastObject = 0;
        TablePlace place; // in the innermost table
    };
    // The IDs and properties of all nodes, and nothing where a cell ends: with the lists and styles all that
    // list labels depend on.
    using Shape = std::vector<std::pair<BlockId, std::shared_ptr<const void>>>;

    Ref<BlockList::Chunk> chunk;
    std::vector<Place> paragraphs;      // all, in reading order
    std::vector<FieldUse> uses;         // sorted within each paragraph
    std::vector<std::uint32_t> objects; // where they are in each paragraph that is not deleted
    Shape shape;
};

struct StorySummary {
    std::vector<std::shared_ptr<const FieldSummary>> pieces;
};

// Of all stories, the body first, as computeListLabels() has them. Takes what it can from `previous`.
std::vector<StorySummary> summarize(const Document& document, const std::vector<StorySummary>& previous);

} // namespace de
