#include "layout/inline_content_cache.h"

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

namespace de {

namespace {

bool isSame(const TablePlace& a, const TablePlace& b) {
    return a.table == b.table && a.row == b.row && a.rows == b.rows && a.column == b.column &&
           a.columns == b.columns;
}

bool showsValues(const InlineContent& content, BlockId paragraph, const DerivedData& derived) {
    return std::ranges::all_of(content.fields, [&](const InlineField& field) {
        const FieldValue* value = derived.value(paragraph, field.model);
        const bool isMissing = value && value->missingTarget;
        if (!value || isMissing || field.isSaved) // the saved result is that of the paragraph
            return field.isSaved == (!value || isMissing) && field.missingTarget == isMissing;
        return value->text == std::u16string_view(content.text).substr(field.begin, field.end - field.begin);
    });
}

// About what an entry keeps in memory. The properties are counted for each span, though many share them.
std::size_t sizeOf(const Paragraph& paragraph, const InlineContent& content) {
    return 1000 + (paragraph.text.size() + content.text.size()) * 2 * sizeof(char16_t) +
           paragraph.runs.size() * sizeof(Run) + paragraph.objects.size() * sizeof(InlineObject) +
           content.spans.size() * (sizeof(StyledSpan) + sizeof(SpanLook) + sizeof(RunProps)) +
           content.items.size() * sizeof(InlineItem) + content.fields.size() * sizeof(InlineField);
}

} // namespace

Ref<InlineContent> InlineContentCache::get(const Document& document, const Ref<Paragraph>& paragraph,
                                           const DerivedData& derived, RevisionView view,
                                           StyleResolver& resolver, const TablePlace& place) {
    if (styles_ != document.styles || numbering_ != document.numbering) {
        entries_.clear();
        bytes_ = 0;
        styles_ = document.styles;
        numbering_ = document.numbering;
    }
    if (const auto found = entries_.find(paragraph.get()); found != entries_.end()) {
        const Entry& entry = found->second;
        if (entry.view == view && isSame(entry.place, place) &&
            showsValues(*entry.content, paragraph->id, derived))
            return entry.content;
        bytes_ -= entry.bytes;
        entries_.erase(found);
    }
    auto content = std::make_shared<const InlineContent>(
        inlineContent(document, *paragraph, derived, view, resolver, place));
    const std::size_t bytes = sizeOf(*paragraph, *content);
    if (bytes > maxBytes_)
        return content;
    if (bytes_ + bytes > maxBytes_) {
        entries_.clear();
        bytes_ = 0;
    }
    bytes_ += bytes;
    entries_.emplace(paragraph.get(), Entry{paragraph, content, view, place, bytes});
    return content;
}

} // namespace de
