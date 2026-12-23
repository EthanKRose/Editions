#pragma once

#include "core/base/units.h"
#include "core/model/ids.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The only way layout knows fonts (docs/SPEC.md 7.2). Offsets are UTF-16 code units, lengths are Emu.
namespace de {

// The direction of a paragraph.
enum class Direction : std::uint8_t { LeftToRight, RightToLeft };

// A position on a line: x grows to the right, y downwards.
struct Point {
    Emu x = 0, y = 0;
    bool operator==(const Point&) const = default;
};

// The font that a document asks for. A shaper limits a size it cannot use to the nearest one it can.
struct FontRequest {
    std::u16string family = {};
    Emu size = 0;
    int weight = 400; // 100 to 900, as in OpenType
    bool italic = false;
    int stretch = 100; // the width of glyphs in percent of the usual one, from 1 to 600; not that of spacing
    bool kerning = true;
    bool operator==(const FontRequest&) const = default;
};

// The format of the text from begin up to but not including end.
struct StyledSpan {
    std::uint32_t begin = 0, end = 0;
    FontRequest font;
    Emu letterSpacing = 0;     // added behind each cluster
    std::string language = {}; // BCP 47
    bool operator==(const StyledSpan&) const = default;
};

// Whether a line may or must end behind a cluster.
enum class LineBreak : std::uint8_t { None, Allowed, Mandatory };

// One grapheme cluster, the unit of caret movement and of line breaks. It ends where the next one begins.
// A ligature of several graphemes is several clusters that share its width evenly.
struct Cluster {
    std::uint32_t begin = 0;
    Emu advance = 0;
    LineBreak breakAfter = LineBreak::None;
    bool operator==(const Cluster&) const = default;
};

// The font face that was really used, as a plain value: any thread can make its own font object from it.
// Weight and italic are those that were asked for. Where the family has no such face, the system may imitate
// it, and the face itself does not tell.
struct FontId {
    std::u16string family = {}, style = {};
    Emu size = 0;
    std::uint32_t headChecksum = 0; // of the head table; tells two versions of a face apart
    int weight = 400;
    bool italic = false;
    int stretch = 100; // as in FontRequest: the positions count it already, the glyphs are drawn with it
    bool operator==(const FontId&) const = default;
};

// Vertical measures of a font, all positive.
struct FontMetrics {
    Emu ascent = 0, descent = 0, leading = 0;
    bool operator==(const FontMetrics&) const = default;
};

// Glyphs of one face and one direction, next to each other on a line.
struct GlyphSpan {
    FontId font;
    std::vector<std::uint32_t> glyphs;
    std::vector<Point> positions;        // of each glyph, from the left end of the line and its baseline
    std::vector<std::uint32_t> clusters; // for each glyph, where its cluster begins in the text
    bool rightToLeft = false;
    Emu advance = 0;
    bool operator==(const GlyphSpan&) const = default;
};

// Where a cluster is on a line. It ends where the next one to the right begins, or at the end of the line.
// The glyphs do not tell this for the parts of a ligature and for what is invisible.
struct PlacedCluster {
    std::uint32_t begin = 0; // in the text
    Emu x = 0;               // its left end
    bool rightToLeft = false;
    bool operator==(const PlacedCluster&) const = default;
};

// One line of text, its spans and its clusters from left to right.
struct LineGlyphs {
    std::vector<GlyphSpan> visual;
    std::vector<PlacedCluster> clusters; // all of them
    Emu width = 0, ascent = 0, descent = 0;
    bool operator==(const LineGlyphs&) const = default;
};

// Measured text. Immutable plain data that any thread may read. Only the kind of shaper that made it knows
// what is inside; each kind derives its own class.
class ShapedText {
public:
    ShapedText() = default;
    ShapedText(const ShapedText&) = delete;
    ShapedText(ShapedText&&) = delete;
    ShapedText& operator=(const ShapedText&) = delete;
    ShapedText& operator=(ShapedText&&) = delete;
    virtual ~ShapedText() = default;
};

// Turns text into measured clusters and positioned glyphs. Create, use and destroy an instance on one
// thread. A ShapedText may go to a shaper of the same kind on another thread.
class TextShaper {
public:
    TextShaper() = default;
    TextShaper(const TextShaper&) = delete;
    TextShaper(TextShaper&&) = delete;
    TextShaper& operator=(const TextShaper&) = delete;
    TextShaper& operator=(TextShaper&&) = delete;
    virtual ~TextShaper() = default;

    // Measures one paragraph, or the part of one between tabs and objects. Accepts any text. Spans are in
    // order; where one overlaps an earlier one, the earlier one counts, and a gap continues the span before
    // it. Tabs, line breaks, control characters and U+FFFC become clusters without width or glyphs.
    virtual Ref<ShapedText> shape(std::u16string_view text, std::span<const StyledSpan> spans,
                                  Direction base) = 0;

    // The clusters in logical order, without gaps. The result lives as long as the ShapedText. The last one
    // says whether a line could end there if a letter followed.
    virtual std::span<const Cluster> clusters(const ShapedText&) const = 0;

    // The glyphs of the clusters that begin in [begin, end), placed as one line. The width includes spaces at
    // the end. It is the sum of the advances, except where the line cuts a ligature or ends in a soft hyphen.
    virtual LineGlyphs line(const ShapedText&, std::uint32_t begin, std::uint32_t end) = 0;

    // The measures of the font used for the request, for lines without text.
    virtual FontMetrics metrics(const FontRequest&) = 0;
};

} // namespace de
