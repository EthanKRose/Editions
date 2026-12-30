#include "core/commands/section_steps.h"
#include "core/commands/sections.h"

#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/table_grid.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Breaks, and the columns of a section.

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

Error refusal(const char* message, const char* action) {
    return {ErrorCode::InvalidArgument, message, action};
}

// Whether the paragraph is directly in the body, but for content controls, and contents lists if `inList`.
bool mayBreakAt(const Document& document, BlockId paragraph, bool inList) {
    const std::optional<BlockPath> path = findNode(document, paragraph);
    return path && path->story->kind == StoryKind::Body &&
           std::ranges::none_of(path->levels, [inList](const auto& level) {
               return std::holds_alternative<Ref<Cell>>(level.node) ||
                      (!inList && std::holds_alternative<Ref<FieldBlock>>(level.node));
           });
}

Result<Transaction> insertBreak(const EditContext& context, BreakKind kind, UndoLabel label,
                                const Error& notHere) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    const Draft draft = replacedBy(context, *range, true, [kind](const Ref<RunProps>& /*look*/) {
        return InlineSlice{std::u16string(1, objectCharacter), {}, {shared(Break{kind})}};
    });
    if (!mayBreakAt(draft.document(), draft.caret().block, true))
        return notHere;
    return draft.finish(label);
}

Error doNotFit() {
    return refusal("the columns do not fit between the margins, or are narrower than half an inch",
                   "set the columns");
}

// Whether the columns fit into a section with these properties.
bool fit(const SectionColumns& columns, SectionProps section) {
    section.columnCount.reset();
    section.unequalColumns.reset();
    const Emu width = textWidth(section);
    if (columns.unequal.empty()) {
        const Emu spacing = columns.spacing.value_or(fromTwips(720));
        const Emu count = columns.count;
        return spacing >= 0 && spacing <= width && width - spacing * (count - 1) >= narrowestColumn * count;
    }
    Emu total = 0;
    for (const auto& [each, spaceAfter] : columns.unequal) {
        if (each < narrowestColumn || each > width || spaceAfter < 0 || spaceAfter > width)
            return false;
        total += each + spaceAfter;
    }
    return total - columns.unequal.back().spaceAfter <= width + fromPoints(1); // widths may be rounded
}

void give(SectionProps& section, const SectionColumns& columns) {
    const auto count =
        columns.unequal.empty() ? columns.count : static_cast<std::uint32_t>(columns.unequal.size());
    const bool isOne = count == 1 && columns.unequal.empty();
    section.columnCount = isOne ? std::nullopt : std::optional(count);
    section.columnSpacing = isOne || !columns.unequal.empty() ? std::nullopt : columns.spacing;
    section.columnSeparator = !isOne && columns.hasLine ? std::optional(true) : std::nullopt;
    section.unequalColumns = columns.unequal.empty() ? std::nullopt : std::optional(columns.unequal);
    if (section.unequalColumns)
        section.unequalColumns->back().spaceAfter = 0;
}

} // namespace

// --- Breaks

Result<Transaction> insertPageBreak(const EditContext& context) {
    return insertBreak(
        context, BreakKind::Page, UndoLabel::InsertPageBreak,
        refusal("a page can only end in the text of the body, not in a table", "insert a page break"));
}

Result<Transaction> insertColumnBreak(const EditContext& context) {
    return insertBreak(
        context, BreakKind::Column, UndoLabel::InsertColumnBreak,
        refusal("a column can only end in the text of the body, not in a table", "insert a column break"));
}

Result<Transaction> insertSectionBreak(const EditContext& context, SectionStart start) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    const Draft untracked = withoutRange(context.document, *range, true, context.tracking);
    const Position caret = untracked.caret();
    if (isInControl(untracked.document(), caret.block, caret.offset, caret.offset))
        return refusal("a section cannot end inside an inline content control", "insert a section break");
    Draft draft = paragraphEndedAt(context, *range, untracked);
    const Ref<Paragraph> before = previousSibling(draft.document(), draft.caret().block);
    if (!before || !mayBreakAt(draft.document(), before->id, false))
        return refusal("a section can only end in the text of the body, not in a table or contents list",
                       "insert a section break");

    const std::vector<SectionEnd> sections = sectionsOf(draft.document());
    // The one that holds the place without tracking, where breaks in the selection are gone.
    const std::size_t behind = sectionLeft(untracked, context.document);
    const std::optional<BlockId> end = sectionsOf(context.document)[behind].paragraph;
    const auto found = std::ranges::find_if(
        sections, [&](const SectionEnd& each) { return draft.sectionEndOf(each.paragraph) == end; });
    const SectionEnd& section = found == sections.end() ? sections.back() : *found;
    SectionProps next = *section.props;
    if (next.start || start != SectionStart::NextPage) // which it is if nothing is said
        next.start = start;
    next.pageNumberStart = std::nullopt;
    Revisions revisions(context);
    draft.add(stepFor(draft.document(), {before->id, {}}, *section.props));
    if (next != *section.props)
        draft.add(stepFor(draft.document(), section, recorded(revisions, *section.props, next)));
    draft.placeNewSections(context.document, true, behind);
    return draft.finish(UndoLabel::InsertSectionBreak);
}

Result<Transaction> setColumns(const EditContext& context, const SectionColumns& columns, SectionScope scope,
                               std::optional<std::size_t> section) {
    if (columns.unequal.empty() ? columns.count < 1 || columns.count > mostSectionColumns
                                : columns.unequal.size() > mostSectionColumns)
        return refusal("a section has between 1 and 45 columns", "set the columns");
    const std::vector<SectionEnd> sections = sectionsOf(context.document);
    const auto [first, end] = touched(context, scope, section, sections.size());
    Transaction result{{}, context.selection, UndoLabel::Columns};
    for (std::size_t i = first; i < end; ++i) {
        const SectionProps& old = *sections[i].props;
        if ((columns.count > 1 || !columns.unequal.empty()) && !fit(columns, old))
            return doNotFit();
        SectionProps now = old;
        give(now, columns);
        if (now == old)
            continue;
        if (old.propsChange) { // which must not take the columns back
            PropsChange<SectionProps> record = *old.propsChange;
            SectionProps before = *record.old;
            give(before, columns);
            record.old = shared(std::move(before));
            now.propsChange = shared(std::move(record));
        }
        result.steps.push_back(stepFor(context.document, sections[i], std::move(now)));
    }
    if (result.steps.empty())
        return Transaction{};
    return result;
}

} // namespace de
