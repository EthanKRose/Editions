#include "core/derived/outline.h"

#include "core/derived/placed_walk.h"
#include "core/derived/visible_text.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <utility>

namespace de {

namespace {

std::u16string textOf(const Paragraph& paragraph, const TablePlace& place, const FieldValues& values,
                      HiddenRuns& hidden) {
    std::u16string result;
    appendVisible(result, paragraph, place, hidden, 0, static_cast<std::uint32_t>(paragraph.text.size()), 0,
                  [&](std::uint32_t offset, const Field& field) {
                      const FieldValue* value = values.find(paragraph.id, offset);
                      return value ? value->text : savedText(field, paragraph.props, place, hidden);
                  });
    std::ranges::replace_if(result, [](char16_t c) { return c == u'\n' || c == u'\t'; }, u' ');
    if (result.find_first_not_of(u' ') == std::u16string::npos)
        result.clear();
    return result;
}

} // namespace

std::vector<OutlineEntry> computeOutline(const Document& document, const FieldValues& values) {
    std::vector<OutlineEntry> result;
    StyleResolver resolver;
    HiddenRuns hidden(document);
    walkPlaced(
        document.stories->body()->blocks, {},
        [&](const Paragraph& paragraph, const TablePlace& place) {
            if (paragraph.text.empty())
                return;
            constexpr std::uint32_t bodyText = 9;
            const std::uint32_t level =
                resolver.paragraph(document, paragraph.props, place)->outlineLevel.value_or(bodyText);
            if (level >= bodyText)
                return;
            if (std::u16string text = textOf(paragraph, place, values, hidden); !text.empty())
                result.push_back({{paragraph.id, 0}, level, std::move(text)});
        },
        [](const auto& node) { return hasHeadings(node); });
    return result;
}

std::u16string headingText(const Paragraph& paragraph, const FieldValues& values) {
    HiddenRuns hidden(values);
    return textOf(paragraph, {}, values, hidden);
}

bool hasHeadings(const Row& row) { return !(row.marks && row.marks->deleted); }
bool hasHeadings(const Cell& cell) { return !(cell.marks && cell.marks->deleted); }
bool hasHeadings(const FieldBlock& block) { return !block.field || block.field->kind != FieldKind::Toc; }

} // namespace de
