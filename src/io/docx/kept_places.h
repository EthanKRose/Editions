#pragma once

#include "core/model/document.h"

#include <cstddef>
#include <variant>
#include <vector>

namespace de {

// Internal to the .docx exporter: calls visit(xml) for all objects and blocks of a document that are kept
// without being understood, also for those in the saved results of fields and for what is around content.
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
            visit(*(*wrapper)->shell);
            forEachKept((*wrapper)->children, visit);
        } else if (const auto* contents = std::get_if<Ref<FieldBlock>>(&block)) {
            forEachKept((*contents)->children, visit);
        } else if (const auto* table = std::get_if<Ref<Table>>(&block)) {
            for (const Ref<Row>& row : (*table)->rows) {
                for (const Ref<OpaqueXml>& shell : row->shells)
                    visit(*shell);
                for (const Ref<Cell>& cell : row->cells) {
                    for (const Ref<OpaqueXml>& shell : cell->shells)
                        visit(*shell);
                    forEachKept(cell->children, visit);
                }
            }
        }
    }
}

template <class Visit> void forEachKept(const Document& document, const Visit& visit) {
    for (const Ref<Story>& story : *document.stories)
        forEachKept(story->blocks, visit);
    for (std::size_t i = 0; i < document.anchors->size(); ++i) {
        const AnchorPayload& payload = *document.anchors->payload(i);
        if (payload.xml)
            visit(*payload.xml);
        for (const OpaqueXml& each : payload.unknown.elements)
            visit(each);
    }
}

} // namespace de
