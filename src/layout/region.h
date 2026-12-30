#pragma once

#include "core/base/units.h"
#include "core/model/ids.h"

#include <algorithm>
#include <compare>
#include <cstdint>

namespace de {

// The largest length that layout takes from a document, the widest page of Word. Files can say anything; with
// this limit, no sum over a document gets near the end of Emu.
inline constexpr Emu maxLength = fromPoints(1584);
constexpr Emu limited(Emu length, Emu least = 0) { return std::clamp(length, least, maxLength); }

// On a page: x to the right and y down from its top left corner.
struct Rect {
    Emu x = 0, y = 0, width = 0, height = 0;
    auto operator<=>(const Rect&) const = default;
};

// The page that a header or footer is on, seen from the corner of its text, with the margins of the page.
struct StoryPage {
    Rect page, margins;
    auto operator<=>(const StoryPage&) const = default;
};

// That of the notes is at the foot of the columns, inside the body. That of a cell is only a width.
enum class RegionKind : std::uint8_t { Body, Header, Footer, Note };

// A rectangle that content flows into (docs/SPEC.md 7.3).
struct Region {
    RegionKind kind = RegionKind::Body;
    Rect rect = {};
    StoryId story = {}; // that a header or footer shows; 0 for the body, and where there is none
    bool isCut = false; // the content is higher, and what is below the end of `rect` is not shown
    bool operator==(const Region&) const = default;
};

} // namespace de
