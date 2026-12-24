#include "core/commands/format_steps.h"

#include "core/commands/cell_selection.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <variant>

namespace de {

const Ref<RunProps>& SharedPatch::operator()(const Ref<RunProps>& old) {
    const auto [found, isNew] = known_.try_emplace(old.get(), old);
    if (isNew)
        if (RunProps now = change_(*old); now != *old)
            found->second = std::make_shared<const RunProps>(std::move(now));
    return found->second;
}

const Ref<ParagraphProps>& SharedProps::operator()(ParagraphProps props) {
    const auto found = std::ranges::find_if(
        recent_, [&props](const Ref<ParagraphProps>& each) { return each && *each == props; });
    if (found != recent_.end())
        return *found;
    Ref<ParagraphProps>& result = recent_.at(next_++ % recent_.size());
    result = std::make_shared<const ParagraphProps>(std::move(props));
    return result;
}

namespace {

std::optional<SetRuns> formatRuns(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to,
                                  SharedPatch& patched, Revisions& revisions) {
    SetRuns step{paragraph.id, from, to};
    bool isChanged = false;
    std::uint32_t begin = 0;
    for (const Run& run : paragraph.runs) {
        const std::uint32_t start = std::max(begin, from);
        const std::uint32_t end = std::min(run.end, to);
        begin = run.end;
        if (start >= end)
            continue;
        Run now = revisions.formatted(run, patched(run.props)); // with its link
        now.end = end - from;
        isChanged = isChanged || now.props != run.props;
        step.runs.push_back(std::move(now));
    }
    return isChanged ? std::optional(std::move(step)) : std::nullopt;
}

// The field with its saved result formatted, or null if that changes nothing. In one that I inserted, plain
// text is mine too. Recurses with the nesting of fields, which importers and commands cap (SPEC 8.6).
Ref<Field> formatField(const Field& field, bool isMine, SharedPatch& patched, Revisions& revisions) {
    Field result = field;
    bool isChanged = false;
    for (Run& run : result.cached.runs) {
        const Ref<RunProps> now = patched(run.props);
        if (now == run.props)
            continue;
        isChanged = true;
        if (isMine && !run.marks)
            run.props = now;
        else
            run = revisions.formatted(run, now);
    }
    for (InlineObject& object : result.cached.objects)
        if (const auto* inner = std::get_if<Ref<Field>>(&object))
            if (Ref<Field> now = formatField(**inner, isMine, patched, revisions)) {
                object = std::move(now);
                isChanged = true;
            }
    if (!isChanged)
        return nullptr;
    std::vector<Run> merged;
    appendRuns(merged, result.cached.runs);
    result.cached.runs = std::move(merged);
    return std::make_shared<const Field>(std::move(result));
}

// One step for each field in the range of which the saved result changes.
void formatFields(std::vector<Step>& steps, const Paragraph& paragraph, std::uint32_t from, std::uint32_t to,
                  SharedPatch& patched, Revisions& revisions) {
    std::size_t offset = 0;
    for (const InlineObject& object : paragraph.objects) {
        offset = paragraph.text.find(objectCharacter, offset);
        const auto at = static_cast<std::uint32_t>(offset++);
        const auto* field = std::get_if<Ref<Field>>(&object);
        if (!field || at < from || at >= to)
            continue;
        const bool isMine = revisions.isOn() && revisions.isMine(runAt(paragraph, at).marks);
        if (Ref<Field> now = formatField(**field, isMine, patched, revisions))
            steps.emplace_back(ReplaceObject{paragraph.id, at, std::move(now)});
    }
}

// The paragraph after these steps, which are all for it and leave its text alone.
Ref<Paragraph> changedBy(const Paragraph& paragraph, const std::vector<Step>& steps) {
    Paragraph result = paragraph;
    const auto length = static_cast<std::uint32_t>(paragraph.text.size());
    for (const Step& step : steps) {
        if (const auto* runs = std::get_if<SetRuns>(&step)) {
            result.runs = sliceOf(paragraph, 0, runs->from).runs;
            appendRuns(result.runs, runs->runs);
            appendRuns(result.runs, sliceOf(paragraph, runs->to, length).runs);
        } else if (const auto* object = std::get_if<ReplaceObject>(&step)) {
            result = *withObject(result, object->offset, object->object);
        } else if (const auto* attrs = std::get_if<SetBlockAttrs>(&step)) {
            setAttrs(result, std::get<ParagraphAttrs>(attrs->attrs));
        }
    }
    return std::make_shared<const Paragraph>(std::move(result));
}

// Whether the range reaches the empty last paragraph of a story from an earlier one. It is formatted as well:
// no selection can hold more of it.
bool reachesEmptyEnd(const Document& document, const Range& range) {
    return range.from.block != range.to.block && findParagraph(document, range.to.block)->text.empty() &&
           !placeAfter(document, range.to.block);
}

// Whether the last paragraph is not formatted, since the range only reaches its start.
bool leavesOutEnd(const Document& document, const Range& range) {
    return range.to.offset == 0 && range.from.block != range.to.block && !reachesEmptyEnd(document, range);
}

} // namespace

SelectedParagraphs::SelectedParagraphs(const Document& document, const Selection& selection,
                                       const Range& range)
    : range_(range), isEndIncluded_(reachesEmptyEnd(document, range)),
      isEndLeftOut_(leavesOutEnd(document, range)) {
    if (const std::optional<SelectedCells> cells = selectedCells(document, selection))
        inCells_ = paragraphsOf(*cells);
    if (const std::optional<BlockPath> path = findNode(document, range.from.block))
        add(path->story->blocks, nullptr, {});
}

void SelectedParagraphs::add(const BlockList& blocks, const Ref<Table>* table, const TablePlace& place) {
    for (const Block& block : blocks) {
        if (isPast_)
            return;
        std::visit([&](const auto& node) { add(node, table, place); }, block);
    }
}

void SelectedParagraphs::add(const Ref<Paragraph>& paragraph, const Ref<Table>* table,
                             const TablePlace& place) {
    const auto length = static_cast<std::uint32_t>(paragraph->text.size());
    if (inCells_) {
        if (inCells_->contains(paragraph->id))
            result_.push_back({paragraph.get(), table, place, 0, length, true, true, true});
        isPast_ = result_.size() == inCells_->size();
        return;
    }
    const bool isFirst = paragraph->id == range_.from.block;
    if (result_.empty() && !isFirst)
        return;
    isPast_ = paragraph->id == range_.to.block;
    result_.push_back({paragraph.get(), table, place, isFirst ? range_.from.offset : 0,
                       isPast_ ? range_.to.offset : length, !isPast_, !isPast_ || isEndIncluded_,
                       !isPast_ || !isEndLeftOut_});
}

void SelectedParagraphs::add(const Ref<Table>& node, const Ref<Table>* table, const TablePlace& /*outer*/) {
    TablePlace place{node->props, 0, static_cast<std::uint32_t>(node->rows.size())};
    for (const Ref<Row>& row : node->rows) {
        place.column = 0;
        place.columns = static_cast<std::uint32_t>(row->cells.size());
        for (const Ref<Cell>& cell : row->cells) {
            add(cell->children, table ? table : &node, place);
            ++place.column;
        }
        ++place.row;
    }
}

void SelectedParagraphs::add(const Ref<Wrapper>& node, const Ref<Table>* table, const TablePlace& place) {
    add(node->children, table, place);
}

void SelectedParagraphs::add(const Ref<FieldBlock>& node, const Ref<Table>* table, const TablePlace& place) {
    add(node->children, table, place);
}

void formatText(std::vector<Step>& steps, const Selected& selected, SharedPatch& patched,
                Revisions& revisions) {
    if (const std::optional<SetRuns> step =
            formatRuns(*selected.paragraph, selected.begin, selected.end, patched, revisions))
        steps.emplace_back(*step);
    formatFields(steps, *selected.paragraph, selected.begin, selected.end, patched, revisions);
}

void FormatSteps::add(const Selected& selected, std::vector<Step> steps) {
    if (selected.table != table_)
        finishTable();
    table_ = selected.table;
    if (steps.empty())
        return;
    if (table_)
        changed_.emplace(selected.paragraph->id, changedBy(*selected.paragraph, steps));
    else
        std::ranges::move(steps, std::back_inserter(steps_));
}

std::vector<Step> FormatSteps::all() && {
    finishTable();
    return std::move(steps_);
}

void FormatSteps::finishTable() {
    if (!changed_.empty())
        formatInTable(steps_, *table_, changed_);
}

Transaction withSelection(const EditContext& context, std::vector<Step> steps, UndoLabel label) {
    if (steps.empty())
        return {};
    return {std::move(steps), context.selection, label};
}

} // namespace de
