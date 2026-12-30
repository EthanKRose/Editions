#pragma once

#include "core/base/units.h"
#include "core/derived/list_labels.h"
#include "core/model/ids.h"
#include "core/model/properties.h"
#include "layout/floats.h"
#include "layout/inline_content.h"
#include "layout/region.h"
#include "layout/text_shaper.h"

#include <cstdint>
#include <string>
#include <vector>

// Turns the display text of a paragraph into lines (docs/SPEC.md 7.2). Everything is a plain value in Emu.
namespace de {

// Something on a line, from its left end.
struct LinePart {
    enum class Kind : std::uint8_t {
        Text,
        Tab,
        // An image, or a note mark or opaque object, of which `glyphs` are the text to show, without
        // clusters. A note whose mark is in the text shows nothing.
        Object,
        Label,  // of the list; it has no text in the paragraph. If it has a leader, it is the tab behind it
        Anchor, // the place of a float in the text, without width
    };

    Kind kind = Kind::Text;
    std::uint32_t begin = 0, end = 0; // in the display text; both are the start of the line for a label
    Emu x = 0, width = 0;             // from the left edge of the region
    // Positions are from x and the baseline and already moved up or down for superscript, subscript and
    // RunProps::raise. Clusters are offsets in the display text, except for a label.
    LineGlyphs glyphs = {};
    Emu height = 0;            // of an object, above the baseline
    std::u16string shown = {}; // the text of an object, or of a label before labelText()
    TabLeader leader = TabLeader::None;
    bool operator==(const LinePart&) const = default;
};

// One line. Its place on the page is up to the page.
struct Line {
    // In the display text, with the spaces and the break at its end. The next line begins at `end`.
    std::uint32_t begin = 0, end = 0;
    Emu height = 0, baseline = 0; // the baseline from the top of the line
    std::vector<LinePart> parts;  // from left to right; they have all of the text but breaks
    bool endsPage = false;        // a page or column break is its last character
    bool endsColumn = false;      // and that is a column break
    // From the left edge of the region: the end of the text where the paragraph starts, which is on the right
    // in right-to-left text. If there is no text, where it would be, for the caret.
    Emu start = 0;
    Emu above = 0; // left empty between the line before and its top, where floats leave no room for text
    bool operator==(const Line&) const = default;
};

struct ParagraphLayout {
    std::vector<Ref<Line>> lines; // shared by the pages they are on
    // The lines are the same at least in regions of these widths, from the least up to the most. Known only
    // for text that starts at the left edge and has no tabs; else there are none.
    Emu leastWidth = 1, mostWidth = 0;
};

// All that the lines of a paragraph depend on. Refers to the caller's objects.
struct ParagraphInput {
    const InlineContent& content;
    const ParagraphProps& props;         // resolved, as is the look of the mark: every value is set
    const RunProps& mark;                // gives an empty line its height
    const ListLabel* label = nullptr;    // null: no list item
    const RunProps* labelLook = nullptr; // resolved; set with `label`
    Emu defaultTabStop = fromTwips(720);
    std::uint32_t notesBefore = 0; // the number of the note before this paragraph, or one less than the first
    NumberFormat noteFormat = NumberFormat::Decimal; // one that writes nothing counts as this one
};

// The lines of a paragraph in a region of this width, from the one that begins at `fromOffset` on, which is 0
// or the begin of a line that this returned for the same input. Takes any input. There is always a line, and
// each takes at least one cluster, if there is one, even if that is wider than the region. The time is in
// proportion to the length of the text.
//
// Rules, where SPEC 7.2 leaves a choice:
// - Spaces at the end of a line may reach over its end. A line may also break before and behind a tab, an
//   image and an opaque object, but not before a note mark.
// - A line break or a separator at the end of the text is followed by an empty line, a page break is not.
// - Tab stops count from the edge of the region. A hanging indent is one too. A stop behind the end of the
//   line counts as being there, if text is aligned to it or nothing else is on the line; else the tab goes to
//   the next line. Text at a decimal stop is aligned at its first period. Bar tabs are no stops, and drawing
//   them is left to the painter.
// - Indents leave half an inch for text, or a quarter of a region that is narrower than two inches: first the
//   one at the end gives way to that, then the one at the start. Behind a list label, a stop over the end of
//   the line counts as the last place that leaves this room. Negative indents may reach out of the region.
// - Justified text widens its spaces behind the last tab, also before a line break, as Word does. The last
//   line and one before a page break stay as they are, except with Alignment::Distribute.
// - A multiple of the line height adds space below the text, or takes it away above. An exact or least height
//   does both above. The paragraph mark counts for the height of the last line.
ParagraphLayout breakLines(const ParagraphInput& input, TextShaper& shaper, Emu width,
                           std::uint32_t fromOffset = 0);

// The same beside floats (docs/SPEC.md 7.6). Lines that touch none are as breakLines() makes them. The last
// lines are missing if they are far below the end of the room: at least three are behind that, or all.
//
// - A line goes on behind a float: its text fills the parts from the side where the paragraph starts. Each is
//   aligned and justified alone.
// - Beside a float, no word is broken: a part that is too narrow for the next one stays empty, and a line
//   with nothing in it goes below the float.
// - An indent counts from the edge of the region, or of the float if that is farther in. The first line and
//   the label of a list stand out from there as they do elsewhere. Tab stops count from the region.
ParagraphLayout breakLinesAround(const ParagraphInput& input, TextShaper& shaper, Emu width,
                                 std::uint32_t fromOffset, const LineRoom& room);

// How wide a region the text of a paragraph asks for, with its indents: so that no word is broken, and so
// that a line ends only at a break. A float that text keeps away from is a word of its own. Not negative.
struct ContentWidths {
    Emu least = 0, most = 0;
    bool operator==(const ContentWidths&) const = default;
};
ContentWidths contentWidths(const ParagraphInput& input, TextShaper& shaper);

// Where the lines of a paragraph with these resolved properties begin and end in a region of this width, from
// the side where its text starts. A first line that hangs out counts, one that is indented does not.
struct TextEdges {
    Emu start = 0, end = 0;
    bool operator==(const TextEdges&) const = default;
};
TextEdges textEdges(const ParagraphProps& props, Emu width);

// How far a line shows to the side where the paragraph ends, from the left edge of a region of this width: to
// the edge of the region, or to the text that reaches out of it. Farther out there are only spaces at the end
// of the line.
Emu shownEnd(const Line& line, const InlineContent& content, Emu width, bool isRightToLeft);

// The space between two paragraphs with these resolved properties: that behind the first and that before the
// second, each left out if it is contextual and the styles are the same. Without a paragraph above, the space
// before the lower one. Automatic space is 14 points, once if both sides have it.
Emu spaceBetween(const ParagraphProps* above, const ParagraphProps& below);

} // namespace de
