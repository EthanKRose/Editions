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
    std::size_t changes = 0, pictures = 0;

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

    // Text around the outline of a picture, places that depend on a letter or on the side of the sheet, and
    // pictures that keep others away or leave their cell.
    bool isShownSimpler(const ImageLayout& layout) const {
        if (!layout)
            return false;
        const auto isSimpler = [](const FloatPosition& position) {
            return position.origin == FloatOrigin::Line || position.origin == FloatOrigin::Character ||
                   position.alignment == FloatAlignment::Inside ||
                   position.alignment == FloatAlignment::Outside;
        };
        return layout->wrap == WrapMode::Tight || layout->wrap == WrapMode::Through ||
               !layout->allowOverlap || (isInCell_ && !layout->layoutInCell) ||
               isSimpler(layout->horizontal) || isSimpler(layout->vertical);
    }

    void add(const SectionProps& section) { count(changes, section.propsChange != nullptr); }

private:
    bool isInCell_ = false;

    static void count(std::size_t& counted, bool isOne) { counted += isOne ? 1 : 0; }

    void add(const Paragraph& paragraph) {
        count(changes, paragraph.propsChange != nullptr);
        count(changes, paragraph.mark.marks != nullptr);
        for (const Run& run : paragraph.runs)
            count(changes, run.marks && run.marks->formatted);
        for (const InlineObject& object : paragraph.objects)
            if (const auto* image = std::get_if<Ref<Image>>(&object))
                count(pictures, isShownSimpler((*image)->layout));
        if (paragraph.mark.sectionBreak)
            add(*paragraph.mark.sectionBreak);
    }

    void add(const Table& table) {
        count(changes, table.propsChange != nullptr);
        for (const Ref<Row>& row : table.rows) {
            count(changes, row->marks || row->propsChange);
            for (const Ref<Cell>& cell : row->cells) {
                count(changes, cell->marks || cell->propsChange);
                const bool wasInCell = std::exchange(isInCell_, true);
                add(cell->children);
                isInCell_ = wasInCell;
            }
        }
    }
};

} // namespace

void reportNotShown(const Document& document, DocxReading& reading) {
    Counts counts;
    counts.add(document.stories->body()->blocks);
    counts.add(*document.finalSection);
    for (const Ref<Story>& story : *document.stories)
        if (story->kind != StoryKind::Body)
            counts.add(story->blocks);
    const std::initializer_list<std::pair<std::string_view, std::size_t>> kinds{
        {"w:comment", document.comments->all().size()},
        {"w:rPrChange", counts.changes},
        {"wp:anchor", counts.pictures}};
    for (const auto& [name, count] : kinds)
        for (std::size_t i = 0; i < count; ++i)
            reading.add(LossSeverity::Preserved, LossCode::NotShown, name);
}

} // namespace de
