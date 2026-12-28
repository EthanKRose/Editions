#include "io/docx/not_shown.h"

#include <cstddef>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <variant>

namespace de {

namespace {

class Counts {
public:
    std::size_t changes = 0, columns = 0, starts = 0, pictures = 0;

    void add(const BlockList& blocks) {
        for (const Block& block : blocks) {
            if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block))
                add(**paragraph);
            else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block))
                add((*wrapper)->children);
            else if (const auto* contents = std::get_if<Ref<FieldBlock>>(&block))
                add((*contents)->children);
            else if (const auto* table = std::get_if<Ref<Table>>(&block))
                add(**table);
        }
    }

    // In the order of the document.
    void add(const SectionProps& section) {
        count(changes, section.propsChange != nullptr);
        count(columns, section.unequalColumns ? section.unequalColumns->size() > 1
                                              : section.columnCount.value_or(1) > 1);
        // How the first one starts makes no difference.
        count(starts,
              sections_++ != 0 && section.start.value_or(SectionStart::NextPage) != SectionStart::NextPage);
    }

private:
    static void count(std::size_t& counted, bool isOne) { counted += isOne ? 1 : 0; }

    void add(const Paragraph& paragraph) {
        count(changes, paragraph.propsChange != nullptr);
        count(changes, paragraph.mark.marks != nullptr);
        for (const Run& run : paragraph.runs)
            count(changes, run.marks && run.marks->formatted);
        for (const InlineObject& object : paragraph.objects)
            if (const auto* image = std::get_if<Ref<Image>>(&object))
                count(pictures, (*image)->layout.has_value());
        if (paragraph.mark.sectionBreak)
            add(*paragraph.mark.sectionBreak);
    }

    void add(const Table& table) {
        count(changes, table.propsChange != nullptr);
        for (const Ref<Row>& row : table.rows) {
            count(changes, row->marks || row->propsChange);
            for (const Ref<Cell>& cell : row->cells) {
                count(changes, cell->marks || cell->propsChange);
                add(cell->children);
            }
        }
    }

    std::size_t sections_ = 0;
};

} // namespace

void reportNotShown(const Document& document, DocxReading& reading) {
    Counts counts;
    counts.add(document.stories->body()->blocks);
    counts.add(*document.finalSection);
    std::size_t notes = 0;
    for (const Ref<Story>& story : *document.stories) {
        notes += story->kind == StoryKind::Footnote ? 1 : 0;
        if (story->kind != StoryKind::Body)
            counts.add(story->blocks);
    }
    const std::initializer_list<std::pair<std::string_view, std::size_t>> kinds{
        {"w:comment", document.comments->all().size()},
        {"w:rPrChange", counts.changes},
        {"w:footnote", notes},
        {"w:cols", counts.columns},
        {"w:type", counts.starts},
        {"wp:anchor", counts.pictures}};
    for (const auto& [name, count] : kinds)
        for (std::size_t i = 0; i < count; ++i)
            reading.add(LossSeverity::Preserved, LossCode::NotShown, name);
}

} // namespace de
