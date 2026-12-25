#pragma once

#include "core/base/units.h"
#include "core/model/ids.h"
#include "core/model/opaque.h"
#include "core/model/properties.h"
#include "core/model/revisions.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace de {

// What stands inside a paragraph (SPEC 4.2, 4.5, 4.6). Immutable once shared; equality is deep.

// Stands in the text for each inline object.
inline constexpr char16_t objectCharacter = 0xFFFC;

// Its pointer is its identity: runs that share it are one link, runs with equal but separate ones are two.
// Unknown content belongs to the link, not to a run, so it never keeps runs of one link from being merged.
struct Link {
    std::u16string url;    // empty: a place in this document
    std::u16string anchor; // bookmark name
    std::u16string tooltip;
    UnknownProps unknown = {};

    friend bool operator==(const Link&, const Link&) = default;
};

// Covers [previous end, end) of the text it belongs to.
struct Run {
    std::uint32_t end = 0;
    Ref<RunProps> props = emptyOf<RunProps>(); // direct formatting only; never null
    Ref<RevisionMarks> marks;                  // null for untracked text
    Ref<Link> link;                            // contiguous runs with one pointer are one link
};
bool operator==(const Run&, const Run&);

// Whether two neighbouring runs must be merged: equal formatting and marks, and the same link pointer.
bool sameAttributes(const Run& a, const Run& b);

// Shared, immutable bytes with a hash of them. Copying shares the bytes. Core never decodes them.
class Blob {
public:
    Blob() = default; // no bytes: an image that is linked, not embedded
    explicit Blob(std::vector<std::byte> bytes);

    std::span<const std::byte> bytes() const;
    std::size_t hash() const { return hash_; } // for this process only, never for a file

    friend bool operator==(const Blob& a, const Blob& b);

private:
    Ref<std::vector<std::byte>> bytes_;
    std::size_t hash_ = 0;
};

// Cut from each edge, in 100,000ths of the picture's size; negative adds space.
struct Crop {
    std::int32_t left = 0, top = 0, right = 0, bottom = 0;

    friend bool operator==(const Crop&, const Crop&) = default;
};

enum class WrapMode : std::uint8_t { Square, Tight, Through, TopAndBottom, InFront, Behind };
enum class WrapSide : std::uint8_t { Both, Left, Right, Largest };
enum class FloatOrigin : std::uint8_t { Page, Margin, Column, Paragraph, Line, Character };
enum class FloatAlignment : std::uint8_t { Start, Center, End, Inside, Outside };

struct FloatPosition {
    FloatOrigin origin = FloatOrigin::Column;
    Emu offset = 0;
    std::optional<FloatAlignment> alignment; // set: replaces the offset

    friend bool operator==(const FloatPosition&, const FloatPosition&) = default;
};

struct FloatLayout {
    WrapMode wrap = WrapMode::Square;
    WrapSide side = WrapSide::Both;
    FloatPosition horizontal;
    FloatPosition vertical{FloatOrigin::Paragraph, 0, {}};
    Emu distanceTop = 0, distanceBottom = 0, distanceLeft = 0, distanceRight = 0; // to the text
    std::uint32_t stackOrder = 0;                                                 // higher is in front
    bool allowOverlap = true, layoutInCell = true, lockAnchor = false;

    friend bool operator==(const FloatLayout&, const FloatLayout&) = default;
};

using ImageLayout = std::optional<FloatLayout>; // empty: in the line, like a character

struct Image {
    Blob blob;
    std::uint32_t pixelWidth = 0, pixelHeight = 0; // given by the importer or the UI
    Emu width = 0, height = 0;                     // as displayed
    Crop crop;
    std::u16string altText;
    ImageLayout layout;
    Ref<OpaqueXml> original; // the drawing it came from, or null
};
bool operator==(const Image&, const Image&);

struct NoteRef {
    StoryId story;           // a footnote
    bool customMark = false; // the text after it is its mark, so it gets no number

    friend bool operator==(const NoteRef&, const NoteRef&) = default;
};

enum class BreakKind : std::uint8_t { Page, Column };

struct Break {
    BreakKind kind = BreakKind::Page;

    friend bool operator==(const Break&, const Break&) = default;
};

// FieldCode is a piece of an instruction that is kept in pieces, because it goes over paragraphs or has a
// tracked change in it. There can be any number of them; the others are there once.
enum class MarkerRole : std::uint8_t { None, FieldBegin, FieldCode, FieldSeparate, FieldEnd };

// Whether a marker can be the next one of its field after one with the role `last`, which is None before the
// first (SPEC 4.6).
constexpr bool mayFollow(MarkerRole last, MarkerRole next) {
    return last == MarkerRole::None ? next == MarkerRole::FieldBegin
                                    : next > last || (next == last && next == MarkerRole::FieldCode);
}

struct OpaqueInline {
    Ref<OpaqueXml> xml = emptyOf<OpaqueXml>(); // never null
    MarkerRole role = MarkerRole::None;
    PairId pair; // set for field markers only
};
bool operator==(const OpaqueInline&, const OpaqueInline&);

struct Field;

// Each takes one U+FFFC in the text. The pointer is never null in a valid document.
using InlineObject = std::variant<Ref<Image>, Ref<Field>, Ref<NoteRef>, Ref<Break>, Ref<OpaqueInline>>;
bool operator==(const InlineObject&, const InlineObject&); // deep, unlike == on the pointers inside

// Text with its runs and objects, under the same rules as a paragraph's (SPEC 4.3, rule 2).
struct InlineSlice {
    std::u16string text;
    std::vector<Run> runs;
    std::vector<InlineObject> objects;
};
bool operator==(const InlineSlice&, const InlineSlice&);

enum class FieldKind : std::uint8_t { Page, NumPages, PageRef, Ref, Seq, Toc, Unknown };

struct FieldSpec {
    FieldKind kind = FieldKind::Unknown;
    std::u16string instruction; // the full text, unknown switches included
    std::u16string target;      // bookmark or sequence name
    bool locked = false;
    UnknownProps unknown = {};

    friend bool operator==(const FieldSpec&, const FieldSpec&) = default;
};

struct Field {
    FieldSpec spec;
    InlineSlice cached; // the last saved result
    Ref<RunProps> props = emptyOf<RunProps>();
};
bool operator==(const Field&, const Field&);

} // namespace de
