#include "core/commands/format.h"

#include "core/commands/cell_selection.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/edit/block_path.h"
#include "core/style/overlay.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// Applies a patch once to each property object, so that runs that share theirs share the result as well.
class SharedPatch {
public:
    explicit SharedPatch(const RunPropsPatch& patch) : patch_(patch) {}

    // The same object if nothing changes. It keeps none of the old ones alive: the document does.
    const Ref<RunProps>& operator()(const Ref<RunProps>& old) {
        const auto [found, isNew] = known_.try_emplace(old.get(), old);
        if (isNew)
            if (RunProps now = patch_.applied(*old); now != *old)
                found->second = std::make_shared<const RunProps>(std::move(now));
        return found->second;
    }

private:
    const RunPropsPatch& patch_;
    std::unordered_map<const RunProps*, Ref<RunProps>> known_;
};

// Gives equal paragraph properties one object, by which StyleResolver knows them.
// shortcut: looks only at the last few different ones; look them up by a hash if documents turn up whose
// paragraphs alternate between more.
class SharedProps {
public:
    const Ref<ParagraphProps>& operator()(ParagraphProps props) {
        const auto found = std::ranges::find_if(
            recent_, [&props](const Ref<ParagraphProps>& each) { return each && *each == props; });
        if (found != recent_.end())
            return *found;
        Ref<ParagraphProps>& result = recent_.at(next_++ % recent_.size());
        result = std::make_shared<const ParagraphProps>(std::move(props));
        return result;
    }

private:
    std::array<Ref<ParagraphProps>, 16> recent_;
    std::size_t next_ = 0;
};

std::optional<SetRuns> formatText(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to,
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

std::optional<SetBlockAttrs> formatMark(const Document& document, const Paragraph& paragraph,
                                        SharedPatch& patched, Revisions& revisions) {
    const Ref<RunProps>& now = patched(paragraph.mark.props);
    if (now == paragraph.mark.props)
        return {};
    ParagraphAttrs attrs = attrsOf(paragraph);
    attrs.mark = revisions.formatted(document, paragraph, now);
    return SetBlockAttrs{paragraph.id, attrs};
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

struct Selected {
    const Paragraph* paragraph; // held by the document, as the table is
    const Ref<Table>* table;    // the outermost one around it, or null
    TablePlace place;           // in the innermost one
    std::uint32_t begin;        // the selected text
    std::uint32_t end;
    bool hasEnd;    // whether the end of the paragraph is selected
    bool hasMark;   // whether that end is formatted
    bool isTouched; // whether the paragraph itself is formatted: not if the selection only reaches its start
};

// As paragraphsIn(), with the tables, or the paragraphs in the selected cells. Recurses with the nesting of
// blocks, which importers and commands cap (SPEC 5.5, 8.6).
class SelectedParagraphs {
public:
    SelectedParagraphs(const Document& document, const Selection& selection, const Range& range)
        : range_(range), isEndIncluded_(reachesEmptyEnd(document, range)),
          isEndLeftOut_(leavesOutEnd(document, range)) {
        if (const std::optional<SelectedCells> cells = selectedCells(document, selection))
            inCells_ = paragraphsOf(*cells);
        if (const std::optional<BlockPath> path = findNode(document, range.from.block))
            add(path->story->blocks, nullptr, {});
    }
    const std::vector<Selected>& all() const { return result_; }

private:
    void add(const BlockList& blocks, const Ref<Table>* table, const TablePlace& place) {
        for (const Block& block : blocks) {
            if (isPast_)
                return;
            std::visit([&](const auto& node) { add(node, table, place); }, block);
        }
    }
    void add(const Ref<Paragraph>& paragraph, const Ref<Table>* table, const TablePlace& place) {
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
    void add(const Ref<Table>& node, const Ref<Table>* table, const TablePlace& /*outer*/) {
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
    void add(const Ref<Wrapper>& node, const Ref<Table>* table, const TablePlace& place) {
        add(node->children, table, place);
    }
    void add(const Ref<FieldBlock>& node, const Ref<Table>* table, const TablePlace& place) {
        add(node->children, table, place);
    }
    void add(const Ref<OpaqueBlock>& /*node*/, const Ref<Table>* /*table*/, const TablePlace& /*place*/) {}

    Range range_;
    bool isEndIncluded_;
    bool isEndLeftOut_;
    std::optional<std::unordered_set<BlockId>> inCells_;
    std::vector<Selected> result_;
    bool isPast_ = false;
};

// The steps for paragraphs in reading order. Those in a table become one step for the outermost table, since
// each step in it copies its row list.
class FormatSteps {
public:
    void add(const Selected& selected, std::vector<Step> steps) {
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

    std::vector<Step> all() && {
        finishTable();
        return std::move(steps_);
    }

private:
    void finishTable() {
        if (!changed_.empty())
            formatInTable(steps_, *table_, changed_);
    }

    std::vector<Step> steps_;
    const Ref<Table>* table_ = nullptr; // whose paragraphs come now
    std::map<BlockId, Ref<Paragraph>> changed_;
};

Transaction withSelection(const EditContext& context, std::vector<Step> steps, UndoLabel label) {
    if (steps.empty())
        return {};
    return {std::move(steps), context.selection, label};
}

} // namespace

Transaction applyRunProps(const EditContext& context, const RunPropsPatch& patch) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    const Position from = range->from;
    SharedPatch patched(patch);
    Revisions revisions(context);
    if (range->isEmpty()) {
        const Ref<Paragraph> paragraph = findParagraph(context.document, from.block);
        Transaction result;
        if (paragraph->text.empty())
            if (const std::optional<SetBlockAttrs> step =
                    formatMark(context.document, *paragraph, patched, revisions))
                result = withSelection(context, {*step}, UndoLabel::CharacterFormat);
        // In an empty paragraph the mark is enough, unless something was chosen before it became empty.
        if (context.typingProps)
            result.typingProps = patched(context.typingProps);
        else if (!paragraph->text.empty())
            result.typingProps =
                patched(newRunAt(*paragraph, from.offset, from.offset, context.tracking).props);
        return result;
    }

    FormatSteps all;
    const SelectedParagraphs selection(context.document, context.selection, *range);
    for (const Selected& selected : selection.all()) {
        const Paragraph* paragraph = selected.paragraph;
        std::vector<Step> steps;
        if (const std::optional<SetRuns> step =
                formatText(*paragraph, selected.begin, selected.end, patched, revisions))
            steps.emplace_back(*step);
        formatFields(steps, *paragraph, selected.begin, selected.end, patched, revisions);
        if (selected.hasMark)
            if (const std::optional<SetBlockAttrs> step =
                    formatMark(context.document, *paragraph, patched, revisions))
                steps.emplace_back(*step);
        all.add(selected, std::move(steps));
    }
    return withSelection(context, std::move(all).all(), UndoLabel::CharacterFormat);
}

Transaction changeParagraphs(const EditContext& context, UndoLabel label, const ChangeParagraph& change) {
    std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    Revisions revisions(context);
    SharedProps withOneObject;
    FormatSteps all;
    const SelectedParagraphs selection(context.document, context.selection, *range);
    for (const Selected& selected : selection.all()) {
        const Paragraph* paragraph = selected.paragraph;
        if (!selected.isTouched)
            continue;
        std::optional<ParagraphProps> now = change(*paragraph, selected.place);
        if (!now || *now == *paragraph->props)
            continue;
        all.add(selected,
                {SetBlockAttrs{paragraph->id, revisions.formatted(context.document, *paragraph,
                                                                  withOneObject(*std::move(now)))}});
    }
    return withSelection(context, std::move(all).all(), label);
}

Transaction applyParagraphProps(const EditContext& context, const ParagraphPropsPatch& patch) {
    return changeParagraphs(context, UndoLabel::ParagraphFormat,
                            [&patch](const Paragraph& paragraph, const TablePlace& /*place*/) {
                                return patch.applied(*paragraph.props);
                            });
}

Transaction alignTo(const EditContext& context, PageSide side) {
    StyleResolver resolver;
    return changeParagraphs(
        context, UndoLabel::ParagraphFormat, [&](const Paragraph& paragraph, const TablePlace& place) {
            const bool isRightToLeft =
                resolver.paragraph(context.document, paragraph.props, place)->rightToLeft.value_or(false);
            ParagraphProps result = *paragraph.props;
            result.alignment = (side == PageSide::Right) != isRightToLeft ? Alignment::End : Alignment::Start;
            return result;
        });
}

namespace {

// Calls visit(paragraph, direct properties) for the selected text, or for what is typed next at a caret,
// until it returns false.
template <class Visit>
void eachLook(const EditContext& context, const Range& range, const SelectedParagraphs& selection,
              const Visit& visit) {
    if (range.isEmpty()) {
        const Position from = range.from;
        const Selected& only = selection.all().front();
        visit(only, context.typingProps
                        ? context.typingProps
                        : newRunAt(*only.paragraph, from.offset, from.offset, context.tracking).props);
        return;
    }
    for (const Selected& selected : selection.all()) {
        const Paragraph& paragraph = *selected.paragraph;
        std::uint32_t start = 0;
        for (const Run& run : paragraph.runs) {
            if (start < selected.end && run.end > selected.begin && !visit(selected, run.props))
                return;
            start = run.end;
        }
        if (paragraph.text.empty() && selected.hasEnd && // only its end is selected
            !visit(selected, paragraph.mark.props))
            return;
    }
}

} // namespace

SelectionLook lookOf(const EditContext& context) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    const SelectedParagraphs selection(context.document, context.selection, *range);
    const Selected& first = selection.all().front();
    StyleResolver resolver;
    const Ref<ParagraphProps> props =
        resolver.paragraph(context.document, first.paragraph->props, first.place);
    SelectionLook result{true, true, true, props->alignment.value_or(Alignment::Start),
                         props->rightToLeft.value_or(false)};
    bool isEmpty = true;
    eachLook(context, *range, selection, [&](const Selected& selected, const Ref<RunProps>& direct) {
        const Ref<RunProps> run =
            resolver.run(context.document, selected.paragraph->props, direct, selected.place);
        result.bold = result.bold && run->bold.value_or(false);
        result.italic = result.italic && run->italic.value_or(false);
        result.underline =
            result.underline && run->underline && run->underline->style != UnderlineStyle::None;
        isEmpty = false;
        return result.bold || result.italic || result.underline;
    });
    if (isEmpty)
        result.bold = result.italic = result.underline = false;
    return result;
}

TextLook textLookOf(const EditContext& context) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    const SelectedParagraphs selection(context.document, context.selection, *range);
    StyleResolver resolver;
    // What all have in common. Equal properties are mostly the same object.
    const auto add = []<class Props>(std::optional<Props>& common, Ref<Props>& last, const Ref<Props>& now) {
        if (!common)
            common = *now;
        else if (now != last)
            keepCommon(*common, *now);
        last = now;
    };
    std::optional<RunProps> text;
    Ref<RunProps> lastRun;
    const auto addText = [&](const Selected& selected, const Ref<RunProps>& direct) {
        add(text, lastRun, resolver.run(context.document, selected.paragraph->props, direct, selected.place));
        return true;
    };
    eachLook(context, *range, selection, addText);
    if (!text)
        eachLook(context, {range->from, range->from}, selection, addText);

    std::optional<ParagraphProps> paragraph;
    Ref<ParagraphProps> lastParagraph;
    for (const Selected& selected : selection.all())
        if (selected.isTouched)
            add(paragraph, lastParagraph,
                resolver.paragraph(context.document, selected.paragraph->props, selected.place));
    return {text.value_or(RunProps{}), paragraph.value_or(ParagraphProps{})};
}

Result<Transaction> applyStyle(const EditContext& context, const StyleId& id) {
    const Ref<Style> style = context.document.styles->find(id);
    if (style && style->kind == StyleKind::Character)
        return applyRunProps(context, RunPropsPatch().set(&RunProps::style, id));
    if (!style || style->kind != StyleKind::Paragraph)
        return Error{ErrorCode::InvalidArgument, "there is no such paragraph or character style", id};
    return changeParagraphs(context, UndoLabel::ParagraphStyle,
                            [&id](const Paragraph& paragraph, const TablePlace& /*place*/) {
                                ParagraphProps now;
                                now.style = id;
                                now.unknown = paragraph.props->unknown;
                                return now;
                            });
}

} // namespace de
