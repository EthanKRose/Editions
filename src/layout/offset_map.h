#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace de {

// Which one of several model offsets to take that share a place on the screen.
enum class Side : std::uint8_t { Before, After };

// Converts between offsets in the text of a paragraph (model) and in the text that is shown for it (display).
// Both are UTF-16 code units; one behind the end counts as the end. Each conversion takes time in proportion
// to the logarithm of the number of parts. A plain value; any thread may read it.
//
// The paragraph is a row of parts, each of one of three kinds:
//   shown as it is     n units of the model are n units of the display
//   hidden             n units of the model are none: hidden or deleted text, field markers, empty fields
//   a field            1 unit of the model is any number of units, which belong to the field as a whole. So
//   does
//                      a letter whose capital is several letters
//
// To the display: the place behind all that is shown of the text before the offset. So an offset before a
// field is where the text of the field begins, one behind it is where that ends, and all offsets in and
// around a hidden part are one place. Places never decrease while offsets grow.
//
// To the model: always a caret stop, which is a grapheme boundary of the model text, hidden text included.
//   Several stops at the place    Side::Before gives the first of them, in front of all that is hidden there;
//                                 Side::After the last, behind it.
//   None                          The place is inside a field or a cluster. Side::Before gives the closest
//                                 stop that is shown before it, Side::After the closest behind it.
// So toModel(toDisplay(x)) is x for every stop x but those behind something hidden at their place, which one
// cannot tell apart on the screen. For the caret, Side::Before is the choice: what is typed there takes the
// look of the visible text before it, not that of the hidden text.
//
// toDisplay() of a caret stop may be inside a cluster of the display text: a combining mark behind a field
// joins the last letter of its value there.
class OffsetMap {
public:
    OffsetMap() = default; // of an empty paragraph
    // For the text of a paragraph, of which append() then describes all parts in their order. Takes time in
    // proportion to the text and does not keep it.
    explicit OffsetMap(std::u16string_view model);

    // The next part. If both lengths are equal it is shown as it is; else one of them is 0, or `model` is 1.
    void append(std::uint32_t model, std::uint32_t display);

    std::uint32_t toDisplay(std::uint32_t model) const;
    std::uint32_t toModel(std::uint32_t display, Side side = Side::Before) const;

    bool operator==(const OffsetMap&) const = default;

private:
    // Where a part begins. It ends where the next one begins, or at the ends below.
    struct Part {
        std::uint32_t model = 0, display = 0;
        bool operator==(const Part&) const = default;
    };
    // A cluster of more than one unit.
    struct Cluster {
        std::uint32_t begin = 0, end = 0;
        bool operator==(const Cluster&) const = default;
    };
    Part endOf(std::size_t part) const;
    const Cluster* clusterAround(std::uint32_t model) const; // null if the offset is a caret stop

    std::vector<Part> parts_;
    std::vector<Cluster> clusters_;
    Part end_;
};

} // namespace de
