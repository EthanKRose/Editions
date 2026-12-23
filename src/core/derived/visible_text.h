#pragma once

#include "core/derived/field_values.h"
#include "core/model/document.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "core/style/resolver.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>

namespace de {

// Internal to src/core: what a reader sees of some text. Hidden text and tracked deleted text do not count,
// nor do field markers and pictures, notes, breaks and opaque objects.

// Tells which runs of one version of a document are hidden, by themselves or by a style. Keeps the styles.
class HiddenRuns {
public:
    HiddenRuns() = default; // knows no styles: only what a run says itself
    explicit HiddenRuns(const Document& document) : HiddenRuns(document.styles, document.numbering) {}
    explicit HiddenRuns(const FieldValues& values); // of the version they were computed from

    // Whether text with these direct properties is hidden in a paragraph with those, at this place.
    bool isHidden(const Ref<RunProps>& run, const Ref<ParagraphProps>& paragraph, const TablePlace& place);

private:
    HiddenRuns(const Ref<StyleSheet>& styles, const Ref<Numbering>& numbering);

    Document styles_; // only its styles and numbering are set
    StyleResolver resolver_;
    std::optional<bool> isAnyStyleHidden_; // empty: not looked for yet
    // Properties that name a style and nothing else. All other direct ones have no say in this, so that each
    // style is resolved once for a paragraph, however many runs have it.
    std::unordered_map<StyleId, Ref<RunProps>> named_;
};

// Its saved result. Fields in it, too, show theirs, as deep as DocumentLimits::fieldNesting. The field is in
// a paragraph with these properties, at this place.
std::u16string savedText(const Field& field, const Ref<ParagraphProps>& paragraph, const TablePlace& place,
                         HiddenRuns& hidden);
// The same without knowing the styles.
std::u16string savedText(const Field& field);

// What a field at this offset shows.
using ShownField = std::function<std::u16string(std::uint32_t offset, const Field& field)>;
// Appends what is seen of [from, to) of the paragraph, in time in proportion to that. `firstObject` is the
// index of the first object that is not before `from`.
void appendVisible(std::u16string& result, const Paragraph& paragraph, const TablePlace& place,
                   HiddenRuns& hidden, std::uint32_t from, std::uint32_t to, std::size_t firstObject,
                   const ShownField& shown);

} // namespace de
