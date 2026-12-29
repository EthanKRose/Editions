#pragma once

#include "core/base/result.h"
#include "core/model/ids.h"
#include "core/model/properties.h"
#include "io/base/limits.h"

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace de {

inline constexpr int rtfFarthestEdge = 4 * 22 * 1440; // twips: of a cell, for both the reader and the writer
inline constexpr int rtfNarrowestCell = 15;           // which the reader still tells from the next one

// Internal to the RTF reader: formatting as the words of the file say it, in its units and with its numbers
// of fonts, colors and styles. Each `{` copies it, so it is small and owns next to nothing.

// Ends the reading. RtfImporter catches it.
struct RtfStopped : std::exception {
    explicit RtfStopped(Error why) : error(std::move(why)) {}
    Error error;
};

// What a few bytes of the file can ask for again and again: looks, styles, lists, cells, pictures.
struct RtfBudget {
    std::size_t most = 0, spent = 0;

    void spend(std::size_t bytes) {
        if (bytes > most - spent)
            throw RtfStopped{tooLarge("formatting, styles and lists", most)};
        spent += bytes;
    }
};

// A set of fields of the enum `Field`, whose values are bits.
template <class Field> class RtfFields {
public:
    bool has(Field field) const { return (bits_ & static_cast<std::uint32_t>(field)) != 0; }
    void set(Field field, bool value = true) {
        const auto bit = static_cast<std::uint32_t>(field);
        bits_ = value ? bits_ | bit : bits_ & ~bit;
    }
    friend auto operator<=>(const RtfFields&, const RtfFields&) = default;

private:
    std::uint32_t bits_ = 0;
};

struct RtfShade {
    int percent = 0, color = 0, fill = 0; // hundredths of a percent; numbers of colors

    friend auto operator<=>(const RtfShade&, const RtfShade&) = default;
};

struct RtfBorder {
    BorderStyle style = BorderStyle::None;
    int width = 0, space = 0, color = 0;

    friend auto operator<=>(const RtfBorder&, const RtfBorder&) = default;
};

// Of characters. The "other" fields are those of \af and its like: of a complex script in text from left to
// right, and the other way round in text from right to left.
struct RtfLook {
    enum class Field : std::uint32_t {
        Bold = 1U << 0U,
        OtherBold = 1U << 1U,
        Italic = 1U << 2U,
        OtherItalic = 1U << 3U,
        Caps = 1U << 4U,
        SmallCaps = 1U << 5U,
        Strike = 1U << 6U,
        DoubleStrike = 1U << 7U,
        Hidden = 1U << 8U,
        NoProof = 1U << 9U,
        RightToLeft = 1U << 10U, // up to here, the value is in `flags`
        Font = 1U << 11U,
        HighFont = 1U << 12U,
        EastFont = 1U << 13U,
        OtherFont = 1U << 14U,
        Size = 1U << 15U,
        OtherSize = 1U << 16U,
        Underline = 1U << 17U,
        UnderlineColor = 1U << 18U,
        Color = 1U << 19U,
        Highlight = 1U << 20U,
        Shade = 1U << 21U,
        Vertical = 1U << 22U,
        Raise = 1U << 23U,
        Spacing = 1U << 24U,
        Kerning = 1U << 25U,
        Scale = 1U << 26U,
        Language = 1U << 27U,
        EastLanguage = 1U << 28U,
        OtherLanguage = 1U << 29U
    };
    RtfFields<Field> said, flags; // since \plain; of the others the defaults hold
    int style = 0;
    int font = 0, highFont = 0, eastFont = 0, otherFont = 0;
    int size = 24, otherSize = 24; // half points
    UnderlineStyle underline = UnderlineStyle::None;
    VerticalPosition vertical = VerticalPosition::Baseline;
    int underlineColor = 0, color = 0, highlight = 0;
    RtfShade shade;
    int raise = 0, spacing = 0, kerning = 0, scale = 100; // half points; twips; half points; percent
    int language = 0, eastLanguage = 0, otherLanguage = 0;

    friend auto operator<=>(const RtfLook&, const RtfLook&) = default;
};

// Shared, and compared by what is in it.
struct RtfTabs {
    Ref<std::vector<TabStop>> stops = emptyOf<std::vector<TabStop>>();

    friend bool operator==(const RtfTabs& a, const RtfTabs& b) {
        return a.stops == b.stops || *a.stops == *b.stops;
    }
    friend std::strong_ordering operator<=>(const RtfTabs& a, const RtfTabs& b) {
        if (a.stops == b.stops)
            return std::strong_ordering::equal;
        return std::lexicographical_compare_three_way(
            a.stops->begin(), a.stops->end(), b.stops->begin(), b.stops->end(),
            [](const TabStop& one, const TabStop& other) {
                return std::tie(one.position, one.kind, one.leader) <=>
                       std::tie(other.position, other.kind, other.leader);
            });
    }
};

struct RtfParagraph {
    enum class Field : std::uint32_t {
        KeepWithNext = 1U << 0U,
        KeepTogether = 1U << 1U,
        PageBreak = 1U << 2U,
        Widows = 1U << 3U,
        Contextual = 1U << 4U,
        AutoBefore = 1U << 5U,
        AutoAfter = 1U << 6U,
        RightToLeft = 1U << 7U, // up to here, the value is in `flags`
        Alignment = 1U << 8U,
        Left = 1U << 9U,
        Right = 1U << 10U,
        Start = 1U << 11U,
        End = 1U << 12U,
        First = 1U << 13U,
        Before = 1U << 14U,
        After = 1U << 15U,
        Line = 1U << 16U,
        Tabs = 1U << 17U,
        List = 1U << 18U,
        Level = 1U << 19U,
        Outline = 1U << 20U,
        Shade = 1U << 21U,
        BorderTop = 1U << 22U, // the others follow in the order of `borders`
        BorderBottom = 1U << 23U,
        BorderLeft = 1U << 24U,
        BorderRight = 1U << 25U,
        BorderBetween = 1U << 26U
    };
    RtfFields<Field> said, flags; // since \pard
    int style = 0;
    Alignment alignment = Alignment::Start; // Start is left and End is right, whatever the direction
    int left = 0, right = 0, start = 0, end = 0, first = 0; // twips, all of these
    int before = 0, after = 0, line = 0;
    bool isLineMultiple = false;
    int list = 0, level = 0, outline = 9;
    std::array<RtfBorder, 5> borders{};
    RtfShade shade;
    RtfTabs tabs;
    std::size_t oldList = 0; // of \pn: its number from 1, or none
    bool isInTable = false;

    friend auto operator<=>(const RtfParagraph&, const RtfParagraph&) = default;
};

struct RtfCellFormat {
    int end = 0; // \cellx
    std::array<RtfBorder, 4> borders{};
    std::array<bool, 4> hasBorder{};
    std::array<int, 4> margins{-1, -1, -1, -1}; // top, bottom, left, right, as the borders; -1: the row's
    RtfShade shade;
    VerticalAlignment vertical = VerticalAlignment::Top;
    int widthKind = 0, width = 0; // \clftsWidth, \clwWidth
    bool startsRows = false, continuesRows = false, continuesColumns = false, noWrap = false;
};

struct RtfRowLook {
    int left = 0, gap = 0, height = 0;
    int widthKind = 0, width = 0;
    std::array<int, 4> margins{-1, -1, -1, -1};
    std::array<RtfBorder, 6> borders{}; // as of a cell, then between rows, and between columns
    std::array<bool, 6> hasBorder{};
    Alignment alignment = Alignment::Start;
    bool isHeader = false, isKept = false, fitsContent = false, isRightToLeft = false;
};
struct RtfRowFormat : RtfRowLook {
    std::vector<RtfCellFormat> cells;
    RtfCellFormat next; // the one that \cellx ends
};

} // namespace de
