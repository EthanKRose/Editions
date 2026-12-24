#include "layout/derived_data.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

namespace de {

bool operator==(const ListLabel& a, const ListLabel& b) {
    return a.paragraph == b.paragraph && a.list == b.list && a.level == b.level && a.text == b.text &&
           a.suffix == b.suffix && a.alignment == b.alignment;
}

const ListLabel* DerivedData::label(BlockId paragraph) const {
    const auto found = labels->find(paragraph);
    return found == labels->end() ? nullptr : &found->second;
}

const FieldValue* DerivedData::value(BlockId paragraph, std::uint32_t offset) const {
    const auto found = pageValues.find({paragraph, offset});
    return found == pageValues.end() ? fields.find(paragraph, offset) : &found->second;
}

std::optional<Emu> DerivedData::extraWidth(BlockId paragraph, std::uint32_t offset) const {
    const auto found = extraWidths.find({paragraph, offset});
    return found == extraWidths.end() ? std::nullopt : std::optional(found->second);
}

DerivedData computeDerivedData(const Document& document, const DerivedData& previous) {
    DerivedData result;
    result.fields = computeFieldValues(document, previous.fields);

    if (result.fields.hasLabelsOf(previous.fields)) { // SPEC 12: as after most edits
        result.labels = previous.labels;
        return result;
    }
    const std::vector<ListLabel> labels = computeListLabels(document);
    const bool isSame = labels.size() == previous.labels->size() &&
                        std::ranges::all_of(labels, [&previous](const ListLabel& label) {
                            const ListLabel* old = previous.label(label.paragraph);
                            return old && *old == label;
                        });
    if (isSame) {
        result.labels = previous.labels;
        return result;
    }
    auto byParagraph = std::make_shared<DerivedData::Labels>();
    byParagraph->reserve(labels.size());
    for (const ListLabel& label : labels)
        byParagraph->emplace(label.paragraph, label);
    result.labels = std::move(byParagraph);
    return result;
}

} // namespace de
