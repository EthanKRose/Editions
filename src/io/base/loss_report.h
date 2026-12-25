#pragma once

#include "core/model/anchors.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// What an import or export kept without understanding it, changed, or left out (SPEC 8.1).
enum class LossSeverity : std::uint8_t { Preserved, Approximated, Lost };

// Which kind of thing. Values are added when a reader or writer needs them.
enum class LossCode : std::uint8_t {
    UnknownElement,    // no rule consumed it; the detail is its name
    DamagedPart,       // of the package, kept as bytes; the detail is its name
    UnreadablePicture, // a placeholder stands for it
    Footnote,          // its text, which pages do not show yet
    OutOfRange,        // a number was brought into the range that we allow; the detail says which
    UnsupportedValue,  // shown as the nearest one that we have; the detail says which
    Repeated,          // the first one with this name or ID counts; the detail says which
    Repaired,          // a broken rule of the format; the detail is the name of the element
    MissingTarget,     // a style, list or part that does not exist; the detail says where and which
    LinkedPicture,     // not in the file and not fetched; the detail is where it is
    NotShown,          // kept, but the document looks another way than it should; the detail is its name
    NotInFormat,       // the format has no place for it; the detail says what
    Encoding,          // characters that are read or will be saved another way; the detail says how
    MarkupAsText,      // stands in the document as text; the detail says which
    More,              // more kinds of things than a report lists
};

// All things of one kind and name together.
struct LossItem {
    LossSeverity severity = LossSeverity::Lost;
    LossCode code = LossCode::UnknownElement;
    std::u16string detail;
    int count = 1;
    std::optional<Position> first; // the place of the first one, if it has one

    friend bool operator==(const LossItem&, const LossItem&) = default;
};

// Comes from the real read or write, so it cannot disagree with it. A plain value.
struct LossReport {
    // A file decides how many different things there are, so the list and each detail end somewhere.
    static constexpr std::size_t mostItems = 200;
    static constexpr std::size_t longestDetail = 200;

    std::vector<LossItem> items;

    bool hasLoss() const;
    // Counts it with the same severity, code and detail if there is such an item. If the list is full, counts
    // it as More of its severity, of which there is always one item at most.
    void add(LossSeverity severity, LossCode code, std::u16string_view detail,
             std::optional<Position> first = {});
};

} // namespace de
