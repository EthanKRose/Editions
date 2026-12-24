#include "core/commands/format.h"

#include "core/commands/draft.h"
#include "core/commands/format_steps.h"
#include "core/commands/revisions.h"
#include "core/edit/block_path.h"
#include "core/style/overlay.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace de {

namespace {

std::optional<SetBlockAttrs> formatMark(const Document& document, const Paragraph& paragraph,
                                        SharedPatch& patched, Revisions& revisions) {
    const Ref<RunProps>& now = patched(paragraph.mark.props);
    if (now == paragraph.mark.props)
        return {};
    ParagraphAttrs attrs = attrsOf(paragraph);
    attrs.mark = revisions.formatted(document, paragraph, now);
    return SetBlockAttrs{paragraph.id, attrs};
}

} // namespace

Transaction applyRunProps(const EditContext& context, const RunPropsPatch& patch) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    const Position from = range->from;
    SharedPatch patched([&patch](const RunProps& old) { return patch.applied(old); });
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
        std::vector<Step> steps;
        formatText(steps, selected, patched, revisions);
        if (selected.hasMark)
            if (const std::optional<SetBlockAttrs> step =
                    formatMark(context.document, *selected.paragraph, patched, revisions))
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

Transaction changeTabStops(const EditContext& context, const std::vector<TabStop>& changes) {
    StyleResolver resolver;
    return changeParagraphs(
        context, UndoLabel::ParagraphFormat, [&](const Paragraph& paragraph, const TablePlace& place) {
            ParagraphProps result = *paragraph.props;
            const std::vector<TabStop> own =
                withTabStops(result.tabs.value_or(std::vector<TabStop>{}), changes);
            result.tabs.reset();
            const std::optional<std::vector<TabStop>> inherited =
                resolver.paragraph(context.document, std::make_shared<const ParagraphProps>(result), place)
                    ->tabs;
            const auto isUseless = [&inherited](const TabStop& stop) {
                return stop.kind == TabKind::Clear &&
                       (!inherited ||
                        std::ranges::find(*inherited, stop.position, &TabStop::position) == inherited->end());
            };
            std::vector<TabStop> kept;
            std::ranges::remove_copy_if(own, std::back_inserter(kept), isUseless);
            if (!kept.empty())
                result.tabs = std::move(kept);
            return result;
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
    return textLookOf(context, [] { return true; }).value_or(TextLook{});
}

std::optional<TextLook> textLookOf(const EditContext& context, const std::function<bool()>& goesOn) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return TextLook{};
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
    TextLook result;
    std::optional<RunProps> text;
    Ref<RunProps> lastRun;
    bool isGivenUp = false;
    result.isUnderlined = true;
    const auto addText = [&](const Selected& selected, const Ref<RunProps>& direct) {
        isGivenUp = !goesOn();
        if (isGivenUp)
            return false;
        const Ref<RunProps> now =
            resolver.run(context.document, selected.paragraph->props, direct, selected.place);
        result.isUnderlined =
            result.isUnderlined && now->underline && now->underline->style != UnderlineStyle::None;
        add(text, lastRun, now);
        return true;
    };
    eachLook(context, *range, selection, addText);
    if (!text && !isGivenUp)
        eachLook(context, {range->from, range->from}, selection, addText);

    ListKinds kinds(context.document);
    std::optional<ParagraphProps> paragraph;
    Ref<ParagraphProps> lastParagraph;
    for (const Selected& selected : selection.all()) {
        if (isGivenUp || !goesOn())
            return {};
        if (!selected.isTouched)
            continue;
        const Ref<ParagraphProps> now =
            resolver.paragraph(context.document, selected.paragraph->props, selected.place);
        if (now == lastParagraph)
            continue;
        const std::optional<ListKind> kind = kinds.of(*now);
        result.list = !paragraph || result.list == kind ? kind : std::nullopt;
        add(paragraph, lastParagraph, now);
    }
    result.text = std::move(text).value_or(RunProps{});
    result.paragraph = std::move(paragraph).value_or(ParagraphProps{});
    return result;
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
