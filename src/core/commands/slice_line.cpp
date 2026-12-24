#include "core/commands/slice_line.h"

#include "core/commands/table_grid.h"
#include "core/edit/block_path.h"
#include "core/edit/step.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

// Recurses with the nesting of blocks, which checkSlice() has limited.

namespace de {

namespace {

// The blocks of a body as the content of one paragraph.
class Line {
public:
    Line(const BlockList& blocks, DropReport& dropped, Hidden hidden) : dropped_(dropped), hidden_(hidden) {
        add(blocks);
    }

    // The end of the last block, if that was selected.
    void end() { separate(); }

    // The document with this as its only paragraph. Nothing if that would be too long.
    std::optional<Document> in(Document content, StoryId body) && {
        if (!fitsParagraph(result_.text.size(), 0))
            return {};
        std::vector<AnchorRecord> anchors;
        for (std::size_t i = 0; i < content.anchors->size(); ++i) {
            AnchorRecord record = content.anchors->at(i);
            for (Position* place : {&record.anchor.start, &record.anchor.end})
                if (const auto found = starts_.find(place->block); found != starts_.end())
                    *place = {result_.id, static_cast<std::uint32_t>(found->second + place->offset)};
            anchors.push_back(std::move(record));
        }
        content.anchors = std::make_shared<const AnchorTable>(std::move(anchors));
        const Block paragraph = std::make_shared<const Paragraph>(std::move(result_));
        replaceStory(content, body,
                     std::make_shared<const Story>(
                         Story{body, StoryKind::Body, BlockList(std::vector<Block>{paragraph}), {}}));
        return content;
    }

private:
    void add(const BlockList& blocks) {
        for (const Block& block : blocks)
            std::visit([this](const auto& node) { add(*node); }, block);
    }
    void add(const Paragraph& paragraph) {
        separate();
        if (result_.id == BlockId{})
            result_.id = paragraph.id;
        starts_.try_emplace(paragraph.id, result_.text.size());
        result_.text += paragraph.text;
        appendRuns(result_.runs, paragraph.runs);
        result_.objects.insert(result_.objects.end(), paragraph.objects.begin(), paragraph.objects.end());
        if (paragraph.mark.sectionBreak)
            ++dropped_[Dropped::SectionBreak];
        look_ = paragraph.mark.props;
        next_ = u'\n';
    }
    void add(const Table& table) {
        for (const Ref<Row>& row : table.rows) {
            count(row->shells);
            for (const Ref<Cell>& cell : row->cells) {
                count(cell->shells);
                if (hidden_ == Hidden::Kept || !continues(*cell))
                    add(cell->children);
                else
                    separate(); // the cell keeps its place in the row
                next_ = u'\t';
            }
            next_ = u'\n';
        }
        lastShells_.clear();
    }
    void count(const std::vector<Ref<OpaqueXml>>& shells) { // neighbours that share a control count once
        for (const Ref<OpaqueXml>& shell : shells)
            if (lastShells_.insert(shell).second)
                ++dropped_[Dropped::ContentControl];
    }
    void add(const Wrapper& wrapper) {
        ++dropped_[Dropped::ContentControl];
        add(wrapper.children);
    }
    void add(const FieldBlock& block) {
        ++dropped_[Dropped::Field];
        add(block.children);
    }
    void add(const OpaqueBlock& /*block*/) { ++dropped_[Dropped::OpaqueContent]; }

    // Puts what separates the paragraph before from what follows it. It looks like the mark of that.
    void separate() {
        if (result_.id == BlockId{})
            return;
        result_.text += next_;
        Run run;
        run.end = 1;
        run.props = look_;
        appendRuns(result_.runs, {run});
    }

    DropReport& dropped_;
    Hidden hidden_;
    Paragraph result_;
    std::unordered_map<BlockId, std::size_t> starts_;
    std::unordered_set<Ref<OpaqueXml>> lastShells_;
    Ref<RunProps> look_;
    char16_t next_ = u'\n';
};

} // namespace

std::optional<Document> asOneLine(const Document& content, bool isEndSelected, DropReport& dropped,
                                  Hidden hidden) {
    const Ref<Story> body = content.stories->body();
    Line line(body->blocks, dropped, hidden);
    if (isEndSelected)
        line.end();
    return std::move(line).in(content, body->id);
}

} // namespace de
