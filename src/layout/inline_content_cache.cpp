#include "layout/inline_content_cache.h"

#include "core/base/document_limits.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace de {

bool operator==(const TablePlace& a, const TablePlace& b) {
    return a.table == b.table && a.row == b.row && a.rows == b.rows && a.column == b.column &&
           a.columns == b.columns;
}

namespace {

bool showsValues(const InlineContent& content, BlockId paragraph, const DerivedData& derived) {
    return std::ranges::all_of(content.fields, [&](const InlineField& field) {
        const FieldValue* value = derived.value(paragraph, field.model);
        const bool isMissing = value && value->missingTarget;
        if (field.isSaved != showsSaved(value) || field.missingTarget != isMissing ||
            field.extraWidth != derived.extraWidth(paragraph, field.model))
            return false;
        if (field.isSaved || field.begin == field.end) // the saved result is that of the paragraph
            return field.isSaved || value->text.empty();
        const auto span = std::ranges::upper_bound(content.spans, field.begin, {}, &StyledSpan::end);
        return shownText(value->text,
                         *content.looks[static_cast<std::size_t>(span - content.spans.begin())].props) ==
               std::u16string_view(content.text).substr(field.begin, field.end - field.begin);
    });
}

// About how much memory content takes. Neither the bytes of images count, which
// the document and its history share, nor what is unknown in properties of runs and fields.
std::size_t sizeOf(const Ref<OpaqueXml>& xml) {
    if (!xml)
        return 0;
    std::size_t result =
        sizeof(OpaqueXml) + xml->xml.size() + (xml->label.size() + xml->plainText.size()) * sizeof(char16_t);
    for (const NamespaceBinding& each : xml->namespaces)
        result += sizeof(NamespaceBinding) + each.prefix.size() + each.uri.size();
    for (const RelationshipRef& each : xml->relationships)
        result += sizeof(RelationshipRef) + each.attribute.size() + each.originalId.size() +
                  each.type.size() + each.target.size();
    return result;
}

std::size_t sizeOf(const std::u16string& text, const std::vector<Run>& runs,
                   const std::vector<InlineObject>& objects, std::size_t depth);

std::size_t sizeOf(const Ref<Image>& image, std::size_t /*depth*/) {
    return sizeof(Image) + image->altText.size() * sizeof(char16_t) + sizeOf(image->original);
}
std::size_t sizeOf(const Ref<Field>& field, std::size_t depth) {
    const InlineSlice& saved = field->cached;
    return sizeof(Field) + (field->spec.instruction.size() + field->spec.target.size()) * sizeof(char16_t) +
           (depth > DocumentLimits().fieldNesting // no command or importer goes deeper
                ? 0
                : sizeOf(saved.text, saved.runs, saved.objects, depth + 1));
}
std::size_t sizeOf(const Ref<NoteRef>& /*note*/, std::size_t /*depth*/) { return sizeof(NoteRef); }
std::size_t sizeOf(const Ref<Break>& /*object*/, std::size_t /*depth*/) { return sizeof(Break); }
std::size_t sizeOf(const Ref<OpaqueInline>& opaque, std::size_t /*depth*/) {
    return sizeof(OpaqueInline) + sizeOf(opaque->xml);
}

std::size_t sizeOf(const std::u16string& text, const std::vector<Run>& runs,
                   const std::vector<InlineObject>& objects, std::size_t depth) {
    std::size_t result =
        text.size() * sizeof(char16_t) + runs.size() * sizeof(Run) + objects.size() * sizeof(InlineObject);
    for (const InlineObject& object : objects)
        result += std::visit([depth](const auto& held) { return sizeOf(held, depth); }, object);
    return result;
}

} // namespace

// The properties are counted for each span, though many share them. Text is counted twice, since
// it may have room to grow.
std::size_t sizeOf(const Paragraph& paragraph, const InlineContent& content) {
    return 1000 + sizeOf(paragraph.text, paragraph.runs, paragraph.objects, 0) +
           (paragraph.text.size() + 2 * content.text.size()) * sizeof(char16_t) +
           content.spans.size() * (sizeof(StyledSpan) + sizeof(SpanLook) + sizeof(RunProps)) +
           content.items.size() * sizeof(InlineItem) + content.fields.size() * sizeof(InlineField);
}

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
        if (entry.view == view && entry.place == place && showsValues(*entry.content, paragraph->id, derived))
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
