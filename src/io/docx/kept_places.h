#pragma once

#include "core/model/document.h"

#include <variant>
#include <vector>

namespace de {

// Internal to the .docx exporter: calls visit(xml) for all objects and blocks of a document that are kept
// without being understood, also for those in the saved results of fields.
template <class Visit> void forEachKept(const std::vector<InlineObject>& objects, const Visit& visit) {
    for (const InlineObject& object : objects) {
        if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object))
            visit(*(*opaque)->xml);
        else if (const auto* field = std::get_if<Ref<Field>>(&object))
            forEachKept((*field)->cached.objects, visit);
    }
}

template <class Visit> void forEachKept(const BlockList& blocks, const Visit& visit) {
    for (const Block& block : blocks) {
        if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block)) {
            forEachKept((*paragraph)->objects, visit);
        } else if (const auto* opaque = std::get_if<Ref<OpaqueBlock>>(&block)) {
            visit(*(*opaque)->xml);
        } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
            forEachKept((*wrapper)->children, visit);
        } else if (const auto* contents = std::get_if<Ref<FieldBlock>>(&block)) {
            forEachKept((*contents)->children, visit);
        } else if (const auto* table = std::get_if<Ref<Table>>(&block)) {
            for (const Ref<Row>& row : (*table)->rows)
                for (const Ref<Cell>& cell : row->cells)
                    forEachKept(cell->children, visit);
        }
    }
}

template <class Visit> void forEachKept(const Document& document, const Visit& visit) {
    for (const Ref<Story>& story : *document.stories)
        forEachKept(story->blocks, visit);
}

} // namespace de
