#pragma once

#include "core/model/document.h"

#include <cstddef>
#include <string>
#include <variant>

namespace de::test {

// All XML and attributes of a document that the model keeps without understanding them, as one text.
class KeptText {
public:
    static std::string of(const Document& document) {
        KeptText all;
        all.addDocument(document);
        return all.text_;
    }

private:
    void add(const OpaqueXml& xml) { text_ += xml.xml + '\n'; }
    void add(const Ref<OpaqueXml>& xml) {
        if (xml)
            add(*xml);
    }
    void add(const UnknownProps& unknown) {
        for (const OpaqueXml& element : unknown.elements)
            add(element);
        for (const UnknownAttribute& each : unknown.attributes)
            text_ += each.element + ' ' + each.name + "=\"" + each.value + "\"\n";
    }
    template <class P> void add(const Ref<P>& props) {
        if (props)
            add(props->unknown);
    }

    void addParagraph(const Paragraph& paragraph) {
        add(paragraph.props);
        add(paragraph.mark.props);
        add(paragraph.mark.sectionBreak);
        for (const Run& run : paragraph.runs)
            add(run.props);
        for (const InlineObject& object : paragraph.objects) {
            if (const auto* image = std::get_if<Ref<Image>>(&object))
                add((*image)->original);
            else if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object))
                add((*opaque)->xml);
        }
    }

    void addBlocks(const BlockList& blocks) {
        for (const Block& block : blocks) {
            if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block)) {
                addParagraph(**paragraph);
            } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
                add((*wrapper)->shell);
                addBlocks((*wrapper)->children);
            } else if (const auto* opaque = std::get_if<Ref<OpaqueBlock>>(&block)) {
                add((*opaque)->xml);
            } else if (const auto* table = std::get_if<Ref<Table>>(&block)) {
                add((*table)->props);
                for (const Ref<Row>& row : (*table)->rows) {
                    add(row->props);
                    for (const Ref<OpaqueXml>& shell : row->shells)
                        add(shell);
                    for (const Ref<Cell>& cell : row->cells) {
                        add(cell->props);
                        for (const Ref<OpaqueXml>& shell : cell->shells)
                            add(shell);
                        addBlocks(cell->children);
                    }
                }
            }
        }
    }

    template <class Owner> void addFormatting(const Owner& owner) {
        add(owner.unknown);
        add(owner.paragraph);
        add(owner.run);
        if constexpr (requires { owner.table; }) {
            add(owner.table);
            add(owner.row);
            add(owner.cell);
        }
    }

    void addDocument(const Document& document) {
        for (const Ref<Story>& story : *document.stories)
            addBlocks(story->blocks);
        for (std::size_t i = 0; i < document.anchors->size(); ++i) {
            add(document.anchors->payload(i)->xml);
            add(document.anchors->payload(i)->unknown);
        }
        add(document.settings);
        add(document.finalSection);
        add(document.styles);
        add(document.styles->defaultParagraph);
        add(document.styles->defaultRun);
        for (const Ref<Style>& style : document.styles->styles) {
            addFormatting(*style);
            for (const TablePartStyle& part : style->parts)
                addFormatting(part);
        }
        add(document.numbering);
        for (const AbstractNumbering& definition : document.numbering->abstracts) {
            add(definition.unknown);
            for (const NumberingLevel& level : definition.levels)
                addFormatting(level);
        }
        for (const NumberingInstance& list : document.numbering->instances) {
            add(list.unknown);
            for (const LevelOverride& changed : list.overrides) {
                add(changed.unknown);
                if (changed.definition)
                    addFormatting(*changed.definition);
            }
        }
    }

    std::string text_;
};

} // namespace de::test
