#include "io/docx/story_writer.h"

#include <variant>

namespace de {

namespace {

// The last paragraph in a list of blocks, which ends with one. None for a table, which cannot be the last.
BlockId lastParagraphOf(const BlockList& blocks) {
    if (blocks.size() == 0)
        return {};
    const Block last = blocks.at(blocks.size() - 1);
    if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&last))
        return (*paragraph)->id;
    if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&last))
        return lastParagraphOf((*wrapper)->children);
    if (const auto* contents = std::get_if<Ref<FieldBlock>>(&last))
        return lastParagraphOf((*contents)->children);
    return {};
}

} // namespace

void StoryWriter::write(const BlockList& blocks) {
    std::vector<Block> all;
    for (const Block& block : blocks)
        all.push_back(block);
    bool isBehindTable = false;
    for (std::size_t i = 0; i < all.size(); ++i) {
        document_.checkStop();
        const Block* const next = i + 1 < all.size() ? &all[i + 1] : nullptr;
        const auto* const table = std::get_if<Ref<Table>>(&all[i]);
        if (table && (*table)->rows.empty())
            continue;
        if (table && isBehindTable) { // Word makes one table of two that touch
            out_.start("w:p");
            out_.end();
            document_.add(LossSeverity::Approximated, LossCode::Repaired, "w:tbl w:tbl");
        }
        isBehindTable = table != nullptr;
        if (table) {
            writeTable(**table);
        } else if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&all[i])) {
            writeParagraph(**paragraph, next);
        } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&all[i])) {
            part_.startShell(*(*wrapper)->shell);
            write((*wrapper)->children);
            part_.endShell();
        } else if (const auto* contents = std::get_if<Ref<FieldBlock>>(&all[i])) {
            writeFieldBlock(**contents);
        } else {
            part_.raw(*std::get<Ref<OpaqueBlock>>(all[i])->xml);
        }
    }
}

// The field is around the text of its paragraphs: it starts in the first one and ends in the last one.
void StoryWriter::writeFieldBlock(const FieldBlock& block) {
    begins_.push_back(block.field.get());
    ++ends_[lastParagraphOf(block.children)];
    write(block.children);
}

} // namespace de
