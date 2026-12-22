#pragma once

#include "core/derived/field_summary.h"
#include "core/derived/list_labels.h"
#include "core/model/document.h"
#include "core/model/ids.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace de {

// Internal to src/core: the numbers of list paragraphs as cross-references show them. Refers to the labels.
class ParagraphNumbers {
public:
    // `labels` are those of the document. Knows only the paragraphs in `asked`.
    ParagraphNumbers(const Document& document, const std::vector<StorySummary>& stories,
                     const std::vector<ListLabel>& labels, const std::unordered_set<BlockId>& asked);

    // The number of `target` as `kind` asks for it, seen from the paragraph `from`: `Own` is its label,
    // `Full` also has the numbers of the levels above that the label leaves out, and `Relative` only those
    // that `from` is not under itself. Without periods at the end; `0` without a number, as in Word.
    std::u16string numberOf(BlockId target, BlockId from, FieldUse::Number kind) const;

private:
    static constexpr std::size_t none = static_cast<std::size_t>(-1);
    // For each level the label that the paragraph is under, itself included.
    struct Context {
        std::array<std::size_t, 9> labels;
        std::array<std::uint16_t, 9> shows; // the levels whose numbers that label has in it, one bit each
        std::size_t own = none;             // the paragraph's level
    };

    const std::vector<ListLabel>& labels_;
    std::unordered_map<BlockId, Context> contexts_;
};

} // namespace de
