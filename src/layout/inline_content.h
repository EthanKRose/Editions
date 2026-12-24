#pragma once

#include "core/model/document.h"
#include "core/style/resolver.h"
#include "layout/derived_data.h"
#include "layout/offset_map.h"
#include "layout/text_shaper.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Compares what is behind two pointers, which may be null, deeply unless it is the same object.
template <class T> bool isEqual(const Ref<T>& a, const Ref<T>& b) { return a == b || (a && b && *a == *b); }

// Which side of tracked changes is shown (docs/SPEC.md 6.7). An input of layout, not a state of the document.
enum class RevisionView : std::uint8_t {
    AllMarkup, // deleted text is shown, and every change is marked
    Final,     // deleted text is hidden, and nothing is marked
};

// How the text of a span looks, for painting.
struct SpanLook {
    Ref<RunProps> props;        // resolved: every value is set (StyleResolver). Never null
    Ref<RevisionMarks> marks;   // null: no tracked change, or RevisionView::Final
    bool missingTarget = false; // a cross-reference to nothing, to be shown as an error
    bool isSmall = false;       // small capitals of letters that were none: see fullSize() in run_font.h
    Emu extraSpacing = 0;       // behind each letter, of a field with an extra width
};
bool operator==(const SpanLook&, const SpanLook&); // deep

// One character of the display text that is no text.
struct InlineItem {
    enum class Kind : std::uint8_t { Tab, LineBreak, PageBreak, ColumnBreak, Image, Note, Opaque };

    std::uint32_t offset = 0; // in the display text; there is `\t`, `\n` or, for an object, U+FFFC
    Kind kind = Kind::Tab;
    InlineObject object = {}; // the object of the model; holds null for a tab and a line break

    // Whether it is a note mark that counts; one with a mark of its own, which is text, does not.
    bool isNumberedNote() const;
};
bool operator==(const InlineItem&, const InlineItem&); // deep

// Where a field is shown.
struct InlineField {
    std::uint32_t model = 0;            // its offset in the paragraph
    std::uint32_t begin = 0, end = 0;   // its text in the display text, which can be empty
    bool isSaved = false;               // shows its saved result, for want of a value or a target
    bool missingTarget = false;         // a cross-reference to nothing
    std::optional<Emu> extraWidth = {}; // of DerivedData, spread over its letters
    bool operator==(const InlineField&) const = default;
};

// A paragraph as it is shaped and shown (docs/SPEC.md 7.1). Its list label is not in it: see
// DerivedData::label(). Immutable once shared; any thread may read it.
//
// Fields. A field shows the text that DerivedData::value() has for it, in one look: that of the first run of
// its saved result that is neither hidden nor deleted, or that of the field itself if there is none. If
// showsSaved(), it shows its saved result as if that stood in the paragraph: with the look of each run, with
// its tabs, breaks, images and other objects as items, without its hidden text and markers, and without its
// deleted text in RevisionView::Final. Fields in a saved result show theirs, as deep as
// DocumentLimits::fieldNesting; what is deeper shows nothing. A cross-reference that all this leaves blank
// shows `missingReference` in the look of the field. Whether a field is hidden or deleted as a whole is up to
// its place in the paragraph, and tracked changes there go before those in the saved result. For the caret
// all of it is one unit: see OffsetMap.
//
// Fonts. A run names up to four fonts, for different scripts. Each character gets the one for its script, and
// marks and joiners that of the character before them. Text in superscript or subscript has two thirds of its
// size; moving it up or down is left to the painter.
//
// Capitals. Text in `caps` or `smallCaps`, that of fields too, is here in upper case. Of small capitals, the
// letters that were none are spans of their own in a smaller font. `caps` goes before `smallCaps`.
struct InlineContent {
    std::u16string text;
    // They cover the text without gaps; neighbours differ in the span or in the look. None if it is empty.
    std::vector<StyledSpan> spans;
    std::vector<SpanLook> looks;     // of each span
    std::vector<InlineItem> items;   // in the order of the text, also those from saved results
    std::vector<InlineField> fields; // those of the paragraph that are not hidden, in order
    OffsetMap map;
};

bool operator==(const InlineContent&, const InlineContent&); // deep

// Text without objects as a run with these properties shows it: in upper case, or as it is.
std::u16string shownText(std::u16string_view text, const RunProps& run);

// Whether a field shows its saved result: it has no value, which is null, or its target is missing. If the
// target is only hidden, the value is `missingReference`, which it shows.
bool showsSaved(const FieldValue* value);

// The display text of a paragraph of the document. `place` is where it is in a table. The time is in
// proportion to the length of the paragraph and of what its fields show or have saved.
InlineContent inlineContent(const Document& document, const Paragraph& paragraph, const DerivedData& derived,
                            RevisionView view, StyleResolver& resolver, const TablePlace& place = {});

} // namespace de
