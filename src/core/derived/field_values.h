#pragma once

#include "core/model/document.h"
#include "core/model/ids.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace de {

// What a cross-reference to nothing shows if nothing of its saved result is visible, or if there is hidden
// text at its target: it is never blank, and the saved result may have that text.
inline constexpr std::u16string_view missingReference = u"Missing reference";

// What a field shows now.
struct FieldValue {
    std::u16string text; // of several paragraphs with line breaks between them
    // Nothing visible is at the target. The text is that of the saved result, which can be empty, or
    // `missingReference` if hidden text is there.
    bool missingTarget = false;

    friend bool operator==(const FieldValue&, const FieldValue&) = default;
};

// The values of the caption numbers and cross-references of one version of a document (SPEC 4.6). Derived:
// computing them never changes the document. Immutable; a copy is cheap and shares everything. It keeps the
// version alive that it was computed from.
class FieldValues {
public:
    // The value of the field at this place, valid as long as this object and its copies. Null if there is no
    // field or core has no value for it, so that it shows its saved result:
    // - page numbers, which layout knows, contents lists and unknown fields,
    // - locked fields, and fields with a switch or number format that Editions does not support,
    // - a Ref in the text of its own bookmark, directly or through other Refs,
    // - deleted text, and Refs after more text than maxReferredText.
    const FieldValue* find(BlockId block, std::uint32_t offset) const;

    // Whether the version these were computed from surely has the list labels of the other one: it has the
    // same styles, numbering and order of paragraphs with their properties. Looks only at the parts of the
    // document that are not shared.
    bool hasLabelsOf(const FieldValues& other) const;

private:
    friend FieldValues computeFieldValues(const Document& document, const FieldValues& previous);
    struct State;
    Ref<State> state_;
};

// How much text all Refs of a document may show together, and how much may be read for that: a small file can
// ask for any amount.
inline constexpr std::uint64_t maxReferredText = std::uint64_t{1} << 20U;

// A Seq counts within its story, by its name without regard to case. It takes the switches \n, \c, \r, \h and
// the formats of number_text.h. A Ref shows the visible text of its bookmark, or with \n, \r or \w the number
// of the paragraph in which that starts, `0` if it has none, always without periods at the end. Of what is in
// that text, a Seq and a Ref show their values. Hidden and tracked deleted text never shows in a value, nor
// does it in the saved results that go into one. A hidden Seq still counts, a deleted one does not.
//
// `previous`, from an earlier version of the same document, makes this faster and never changes the result.
FieldValues computeFieldValues(const Document& document, const FieldValues& previous = {});

} // namespace de
