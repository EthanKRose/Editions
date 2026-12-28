#pragma once

#include "core/base/units.h"
#include "core/model/ids.h"
#include "core/model/opaque.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace de {

// Formatting as plain values (SPEC 4.4). An empty optional means "inherit". Lengths are Emu. What .docx can
// say beyond these fields stays in `unknown`.

using StyleId = std::string; // the .docx style ID; it may name no style (SPEC 4.3, rule 6)

struct Color {
    bool automatic = true;
    std::uint32_t rgb = 0; // 0xRRGGBB, when not automatic

    friend bool operator==(const Color&, const Color&) = default;
};

enum class ShadingPattern : std::uint8_t { Clear, Solid, Percent };

struct Shading {
    ShadingPattern pattern = ShadingPattern::Clear;
    std::uint8_t percent = 0; // for Percent: how much of `color` covers `fill`
    Color color, fill;

    friend bool operator==(const Shading&, const Shading&) = default;
};

enum class BorderStyle : std::uint8_t {
    None,
    Single,
    Thick,
    Double,
    Triple,
    Dotted,
    Dashed,
    DotDash,
    DotDotDash,
    Wave
};

struct Border {
    BorderStyle style = BorderStyle::None;
    std::uint32_t eighthPoints = 0; // line width
    Emu space = 0;                  // between line and content
    Color color;

    friend bool operator==(const Border&, const Border&) = default;
};

enum class NumberFormat : std::uint8_t {
    Decimal,
    DecimalZero, // 01, 02
    LowerLetter,
    UpperLetter,
    LowerRoman,
    UpperRoman,
    Ordinal,
    CardinalText,
    OrdinalText,
    Bullet,
    None
};

enum class UnderlineStyle : std::uint8_t {
    None,
    Single,
    Words,
    Double,
    Thick,
    Dotted,
    Dashed,
    DotDash,
    Wave
};

struct Underline {
    UnderlineStyle style = UnderlineStyle::Single;
    Color color;

    friend bool operator==(const Underline&, const Underline&) = default;
};

enum class Highlight : std::uint8_t {
    None,
    Black,
    Blue,
    Cyan,
    Green,
    Magenta,
    Red,
    Yellow,
    White,
    DarkBlue,
    DarkCyan,
    DarkGreen,
    DarkMagenta,
    DarkRed,
    DarkYellow,
    DarkGray,
    LightGray
};

enum class VerticalPosition : std::uint8_t { Baseline, Superscript, Subscript };

struct RunProps {
    std::optional<StyleId> style; // character style
    std::optional<std::u16string> fontAscii, fontHighAnsi, fontEastAsia, fontComplex;
    std::optional<std::u16string> symbolFont; // of signs whose codes mean something in this font only
    std::optional<Emu> size, sizeComplex;     // the "complex" fields are for right-to-left and Indic scripts
    std::optional<bool> bold, boldComplex, italic, italicComplex;
    std::optional<bool> caps, smallCaps, strike, doubleStrike, hidden;
    std::optional<Underline> underline;
    std::optional<Color> color;
    std::optional<Highlight> highlight;
    std::optional<Shading> shading;
    std::optional<VerticalPosition> verticalPosition;
    std::optional<Emu> raise;                  // baseline shift, negative is down
    std::optional<Emu> letterSpacing;          // added after each character
    std::optional<Emu> kerningFrom;            // smallest font size that is kerned; 0 is never
    std::optional<std::uint32_t> scalePercent; // horizontal
    std::optional<bool> rightToLeft;
    std::optional<std::string> language, languageEastAsia,
        languageComplex; // BCP 47, for spelling and shaping
    std::optional<bool> noSpellCheck;
    UnknownProps unknown;

    friend bool operator==(const RunProps&, const RunProps&) = default;
};

enum class Alignment : std::uint8_t { Start, Center, End, Justify, Distribute };

enum class LineSpacingRule : std::uint8_t { Multiple, AtLeast, Exactly };

struct LineSpacing {
    LineSpacingRule rule = LineSpacingRule::Multiple;
    std::int64_t value = 240; // Multiple: 240ths of a line; otherwise Emu

    friend bool operator==(const LineSpacing&, const LineSpacing&) = default;
};

enum class TabKind : std::uint8_t {
    Start,
    Center,
    End,
    Decimal,
    Bar,
    Clear
}; // Clear removes an inherited stop
enum class TabLeader : std::uint8_t { None, Dot, Hyphen, Underscore, MiddleDot, Heavy };

struct TabStop {
    Emu position = 0;
    TabKind kind = TabKind::Start;
    TabLeader leader = TabLeader::None;

    friend bool operator==(const TabStop&, const TabStop&) = default;
};

struct ParagraphProps {
    std::optional<StyleId> style;
    std::optional<Alignment> alignment;
    std::optional<Emu> indentStart, indentEnd;
    std::optional<Emu> indentFirstLine; // negative is a hanging indent
    std::optional<Emu> spaceBefore, spaceAfter;
    std::optional<bool> spaceBeforeAuto, spaceAfterAuto;
    std::optional<bool> contextualSpacing; // no space between paragraphs of one style
    std::optional<LineSpacing> lineSpacing;
    std::optional<bool> keepWithNext, keepLinesTogether, pageBreakBefore, widowControl;
    std::optional<std::vector<TabStop>> tabs; // merged with the inherited ones
    std::optional<NumId> numbering;
    std::optional<std::uint32_t> numberingLevel; // from 0
    std::optional<std::uint32_t> outlineLevel;   // 0 to 8 are headings, 9 is body text
    std::optional<Border> borderTop, borderBottom, borderStart, borderEnd, borderBetween;
    std::optional<Shading> shading;
    std::optional<bool> rightToLeft;
    UnknownProps unknown;

    friend bool operator==(const ParagraphProps&, const ParagraphProps&) = default;
};

enum class WidthKind : std::uint8_t { Auto, None, Length, Percent };

struct TableWidth {
    WidthKind kind = WidthKind::Auto;
    std::int64_t value = 0; // Length: Emu; Percent: fiftieths of a percent

    friend bool operator==(const TableWidth&, const TableWidth&) = default;
};

// Which conditional parts of the table style apply.
struct TableLook {
    bool firstRow = false, lastRow = false, firstColumn = false, lastColumn = false;
    bool rowBands = false, columnBands = false;

    friend bool operator==(const TableLook&, const TableLook&) = default;
};

struct TableProps {
    std::optional<StyleId> style;
    std::optional<TableWidth> width;
    std::optional<Alignment> alignment; // Start, Center or End
    std::optional<Emu> indent;
    std::optional<bool> fixedLayout; // false: columns fit their content
    std::optional<Border> borderTop, borderBottom, borderStart, borderEnd, borderInsideH, borderInsideV;
    std::optional<Emu> marginTop, marginBottom, marginStart, marginEnd; // of every cell
    std::optional<Emu> cellSpacing;
    std::optional<Shading> shading;
    std::optional<TableLook> look;
    std::optional<std::uint32_t> rowBandSize, columnBandSize; // in table styles
    std::optional<bool> rightToLeft;
    UnknownProps unknown;

    friend bool operator==(const TableProps&, const TableProps&) = default;
};

enum class HeightRule : std::uint8_t { Auto, AtLeast, Exactly };

struct RowProps {
    std::optional<std::uint32_t> gridBefore, gridAfter; // grid columns left empty
    std::optional<TableWidth> widthBefore, widthAfter;
    std::optional<Emu> height;
    std::optional<HeightRule> heightRule;
    std::optional<bool> cantSplit, repeatAsHeader;
    std::optional<Alignment> alignment;
    UnknownProps unknown;

    friend bool operator==(const RowProps&, const RowProps&) = default;
};

enum class VerticalMerge : std::uint8_t { Start, Continue };
enum class VerticalAlignment : std::uint8_t { Top, Center, Bottom };

struct CellProps {
    std::optional<std::uint32_t> gridSpan; // empty: 1
    std::optional<VerticalMerge> verticalMerge;
    std::optional<TableWidth> width;
    std::optional<Border> borderTop, borderBottom, borderStart, borderEnd;
    std::optional<Border> borderInsideH, borderInsideV; // in table styles
    std::optional<Emu> marginTop, marginBottom, marginStart, marginEnd;
    std::optional<Shading> shading;
    std::optional<VerticalAlignment> verticalAlignment;
    std::optional<bool> noWrap;
    UnknownProps unknown;

    friend bool operator==(const CellProps&, const CellProps&) = default;
};

enum class SectionStart : std::uint8_t { NextPage, Continuous, EvenPage, OddPage };
enum class NoteRestart : std::uint8_t { Never, EachSection, EachPage };

struct NoteNumbering {
    std::optional<NumberFormat> format;
    std::optional<std::uint32_t> start;
    std::optional<NoteRestart> restart;

    friend bool operator==(const NoteNumbering&, const NoteNumbering&) = default;
};

struct Column {
    Emu width = 0;
    Emu spaceAfter = 0;

    friend bool operator==(const Column&, const Column&) = default;
};

template <class P> struct PropsChange; // revisions.h

struct SectionProps {
    std::optional<SectionStart> start;
    std::optional<Emu> pageWidth, pageHeight;
    std::optional<bool> landscape; // width and height are already those of the turned page
    std::optional<Emu> marginTop, marginBottom, marginLeft, marginRight, marginHeader, marginFooter, gutter;
    std::optional<std::uint32_t> columnCount;
    std::optional<Emu> columnSpacing;
    std::optional<bool> columnSeparator;
    std::optional<std::vector<Column>> unequalColumns;             // set: replaces count and spacing
    std::optional<StoryId> headerDefault, headerFirst, headerEven; // empty: the previous section's
    std::optional<StoryId> footerDefault, footerFirst, footerEven;
    std::optional<bool> differentFirstPage;
    std::optional<NumberFormat> pageNumberFormat;
    std::optional<std::uint32_t> pageNumberStart; // empty: continue
    NoteNumbering footnotes;
    UnknownProps unknown;
    Ref<PropsChange<SectionProps>> propsChange; // null: no tracked change
};
bool operator==(const SectionProps&, const SectionProps&);

} // namespace de
