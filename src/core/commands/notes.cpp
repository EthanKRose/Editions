#include "core/commands/notes.h"

#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/derived/field_instruction.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"
#include "core/style/stylesheet.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

// The style that Word has for this, if the document does.
std::optional<StyleId> styleNamed(const Document& document, StyleKind kind, std::u16string_view name) {
    const auto& styles = document.styles->styles;
    const auto found = std::ranges::find_if(styles, [&](const Ref<Style>& style) {
        return style->kind == kind && foldedName(style->name) == name;
    });
    return found == styles.end() ? std::nullopt : std::optional((*found)->id);
}

Ref<RunProps> referenceLook(const Document& document, const RunProps& around) {
    RunProps result = around;
    if (const auto style = styleNamed(document, StyleKind::Character, u"footnote reference"))
        result.style = style;
    else
        result.verticalPosition = VerticalPosition::Superscript;
    return shared(std::move(result));
}

Paragraph emptyNote(const Document& document, IdSource& ids) {
    Paragraph result;
    result.id = ids.next<BlockId>();
    result.text = u" ";
    result.runs = {Run{1, emptyOf<RunProps>(), {}, {}}};
    ParagraphProps props;
    props.style = styleNamed(document, StyleKind::Paragraph, u"footnote text");
    if (props.style)
        result.props = shared(std::move(props));
    return result;
}

// All of them in the text, in reading order.
std::vector<Position> referencesTo(const Document& document, StoryId note) {
    std::vector<Position> result;
    walk(document.stories->body()->blocks, [&](BlockId id, const Paragraph* paragraph) {
        if (!paragraph || paragraph->objects.empty())
            return;
        auto object = paragraph->objects.begin();
        for (std::uint32_t i = 0; i < paragraph->text.size(); ++i) {
            if (paragraph->text[i] != objectCharacter)
                continue;
            const auto* reference = std::get_if<Ref<NoteRef>>(&*object++);
            if (reference && (*reference)->story == note)
                result.push_back({id, i});
        }
    });
    return result;
}

// The note with its reference at this offset.
std::optional<StoryId> noteAt(const Paragraph& paragraph, std::uint32_t offset) {
    const std::u16string_view text = paragraph.text;
    if (offset >= text.size() || text[offset] != objectCharacter)
        return {};
    const auto index = std::ranges::count(text.substr(0, offset), objectCharacter);
    const auto* note = std::get_if<Ref<NoteRef>>(&paragraph.objects[static_cast<std::size_t>(index)]);
    return note ? std::optional((*note)->story) : std::nullopt;
}

// The note that a command at this selection is about.
std::optional<StoryId> selectedNote(const Document& document, const Selection& selection) {
    const auto& [anchor, head] = selection;
    const std::optional<BlockPath> path = findNode(document, head.block);
    if (!path)
        return {};
    if (path->story->kind == StoryKind::Footnote)
        return path->story->id;
    const Ref<Paragraph> paragraph = findParagraph(document, head.block);
    const auto [from, to] = std::minmax(anchor.offset, head.offset);
    if (!paragraph || anchor.block != head.block || to - from > 1)
        return {};
    const std::optional<StoryId> before =
        from == to && from > 0 ? noteAt(*paragraph, from - 1) : std::nullopt;
    return before ? before : noteAt(*paragraph, from);
}

} // namespace

std::optional<Position> referenceTo(const Document& document, StoryId note) {
    const std::vector<Position> all = referencesTo(document, note);
    return all.empty() ? std::nullopt : std::optional(all.front());
}

Result<Transaction> insertFootnote(const EditContext& context) {
    const Document& document = context.document;
    const std::optional<Range> selected =
        rangeBetween(document, context.selection.anchor, context.selection.head);
    if (!selected)
        return Transaction{};
    Position at = selected->to;
    if (!selected->isEmpty() && at.offset == 0) // of the last line only its end is selected
        at = placeBefore(document, at.block).value_or(at);
    const std::optional<BlockPath> path = findNode(document, at.block);
    if (!path || path->story->kind != StoryKind::Body)
        return Error{
            ErrorCode::InvalidArgument,
            "a footnote can only be in the text of the body, not in a header, footer, note or comment",
            "insert a footnote"};
    const Paragraph first = emptyNote(document, context.ids);
    const Position start{first.id, 1};
    const Ref<Story> note = shared(Story{
        context.ids.next<StoryId>(), StoryKind::Footnote, BlockList(std::vector<Block>{shared(first)}), {}});
    Draft draft = replacedBy(context, {at, at}, false, [&](const Ref<RunProps>& look) {
        return InlineSlice{std::u16string(1, objectCharacter),
                           {Run{1, referenceLook(document, *look), {}, {}}},
                           {shared(NoteRef{note->id, false})}};
    });
    draft.add(SetPart{SetStory{note}});
    draft.moveCaret(start);
    return draft.finish(UndoLabel::InsertFootnote);
}

Result<Transaction> deleteFootnote(const EditContext& context) {
    const std::optional<StoryId> note = selectedNote(context.document, context.selection);
    std::vector<Position> all = note ? referencesTo(context.document, *note) : std::vector<Position>();
    if (all.empty())
        return Error{ErrorCode::InvalidArgument, "there is no footnote here", "delete a footnote"};
    Draft draft(context.document, all.front());
    Revisions revisions(context);
    for (; !all.empty(); all.pop_back()) // from the last on, so that the others stay in their places
        revisions.deleteRange(draft, {all.back(), {all.back().block, all.back().offset + 1}}, false);
    return draft.finish(UndoLabel::DeleteFootnote);
}

} // namespace de
