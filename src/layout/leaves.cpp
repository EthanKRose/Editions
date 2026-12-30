#include "layout/leaves.h"

#include <algorithm>
#include <cstdint>
#include <variant>

namespace de {

namespace {

class Collector {
public:
    explicit Collector(Leaves& leaves) : leaves_(leaves) {}

    // Recurses with the nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
    void add(const BlockList& blocks, const TablePlace& place) {
        for (const Block& block : blocks)
            std::visit([&](const auto& node) { addNode(node, place); }, block);
    }

private:
    void addNode(const Ref<Paragraph>& node, const TablePlace& place) {
        const bool hasFields = std::ranges::any_of(node->objects, [](const InlineObject& object) {
            return std::holds_alternative<Ref<Field>>(object);
        });
        bool hasNotes = false;
        eachNote(node->objects, [&hasNotes](const NoteRef&) { hasNotes = true; });
        leaves_.all.push_back({&node, nullptr, place, leaves_.sections.size(), hasFields, hasNotes});
        if (node->mark.sectionBreak)
            leaves_.sections.push_back(node->mark.sectionBreak);
    }
    void addNode(const Ref<OpaqueBlock>& node, const TablePlace& place) {
        leaves_.all.push_back({nullptr, node.get(), place, leaves_.sections.size()});
    }
    void addNode(const Ref<FieldBlock>& node, const TablePlace& place) { add(node->children, place); }
    void addNode(const Ref<Wrapper>& node, const TablePlace& place) { add(node->children, place); }
    void addNode(const Ref<Table>& node, const TablePlace& around) {
        const bool isOutermost = !around.table;
        if (isOutermost)
            leaves_.tables.push_back({&node, leaves_.rows.size(), leaves_.all.size(), 0});
        TablePlace place{node->props, 0, static_cast<std::uint32_t>(node->rows.size()), 0, 1};
        for (const Ref<Row>& row : node->rows) {
            const std::size_t first = leaves_.all.size();
            place.column = 0;
            place.columns = static_cast<std::uint32_t>(row->cells.size());
            for (const Ref<Cell>& cell : row->cells) {
                add(cell->children, place);
                ++place.column;
            }
            if (isOutermost)
                leaves_.rows.push_back({leaves_.tables.size() - 1, first, leaves_.all.size()});
            ++place.row;
        }
        if (isOutermost)
            leaves_.tables.back().end = leaves_.all.size();
    }

    Leaves& leaves_;
};

} // namespace

Leaves::Leaves(const Document& document) {
    Collector(*this).add(document.stories->body()->blocks, {});
    sections.push_back(document.finalSection);
    std::vector<NumberFormat> formats;
    formats.reserve(sections.size());
    for (const Ref<SectionProps>& section : sections)
        formats.push_back(noteNumbering(*document.settings, *section).format.value_or(NumberFormat::Decimal));
    for (Leaf& leaf : all)
        leaf.noteFormat = formats[leaf.section];
}

Leaves::Leaves(const Story& story, const Ref<SectionProps>& section) {
    Collector(*this).add(story.blocks, {});
    sections.assign(all.empty() ? 1 : all.back().section + 1, section);
}

const LeafRow* Leaves::rowOf(std::size_t leaf) const {
    const auto found = std::ranges::upper_bound(rows, leaf, {}, &LeafRow::end);
    return found != rows.end() && found->first <= leaf ? &*found : nullptr;
}

std::size_t Leaves::unitOf(std::size_t leaf) const {
    const LeafRow* row = rowOf(leaf);
    return row ? row->first : leaf;
}

NoteNumbering noteNumbering(const DocSettings& settings, const SectionProps& section) {
    const NoteNumbering &own = section.footnotes, &all = settings.footnotes;
    NoteNumbering result;
    result.format = own.format ? own.format : all.format.value_or(NumberFormat::Decimal);
    result.start = own.start ? own.start : all.start.value_or(1);
    result.restart = own.restart ? own.restart : all.restart.value_or(NoteRestart::Never);
    return result;
}

// Recurses with the nesting of fields, which is capped (DocumentLimits::fieldNesting).
void eachNote(const std::vector<InlineObject>& objects, const std::function<void(const NoteRef&)>& visit) {
    for (const InlineObject& object : objects)
        if (const auto* note = std::get_if<Ref<NoteRef>>(&object))
            visit(**note);
        else if (const auto* field = std::get_if<Ref<Field>>(&object))
            eachNote((*field)->cached.objects, visit);
}

std::size_t leavesIn(const Row& row) {
    std::size_t result = 0;
    for (const Ref<Cell>& cell : row.cells)
        result += leavesIn(cell->children);
    return result;
}

std::size_t leavesIn(const BlockList& blocks) {
    std::size_t result = 0;
    for (const Block& block : blocks) {
        if (const auto* table = std::get_if<Ref<Table>>(&block)) {
            for (const Ref<Row>& row : (*table)->rows)
                result += leavesIn(*row);
        } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
            result += leavesIn((*wrapper)->children);
        } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
            result += leavesIn((*field)->children);
        } else {
            ++result;
        }
    }
    return result;
}

} // namespace de
