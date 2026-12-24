#pragma once

#include "core/derived/field_values.h"
#include "core/derived/list_labels.h"
#include "core/model/document.h"

#include <cstdint>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>

namespace de {

bool operator==(const ListLabel&, const ListLabel&);

// What layout shows besides the document itself: list labels and field values of one version of it. A plain
// value that any thread may read; a copy shares the large parts.
struct DerivedData {
    using Labels = std::unordered_map<BlockId, ListLabel>;

    Ref<Labels> labels = emptyOf<Labels>(); // never null
    FieldValues fields;                     // of the same version as the labels
    // Of the fields that depend on pages, by paragraph and offset. See page_numbers.h: in what
    // computeDerivedData() returns, it is empty. A Page field in a header is not here, but laid out for each
    // number.
    using FieldPlace = std::pair<BlockId, std::uint32_t>;
    using PageValues = std::map<FieldPlace, FieldValue>;
    PageValues pageValues = {};
    // How much wider some of these are than their text, or narrower, so that the lines stay as they are
    // (SPEC 7.8). No line breaks in one that is here, also with 0: what is in lines depends only on widths.
    std::map<FieldPlace, Emu> extraWidths = {};

    // The label of a list paragraph, or null. Valid as long as `labels`.
    const ListLabel* label(BlockId paragraph) const;
    // What the field at this place of a paragraph shows: its value from the pages, or else that from
    // `fields`. Null if there is neither: then it shows its saved result. Valid as long as this object is
    // unchanged.
    const FieldValue* value(BlockId paragraph, std::uint32_t offset) const;
    std::optional<Emu> extraWidth(BlockId paragraph, std::uint32_t offset) const;
};

// `previous`, what this returned for an earlier version of the same document, makes it faster and never
// changes the result. The labels are computed again only if a style, a list, or the properties or order of
// paragraphs changed.
DerivedData computeDerivedData(const Document& document, const DerivedData& previous = {});

} // namespace de
