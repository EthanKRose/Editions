#include "core/commands/format_copy.h"

#include "core/commands/draft.h"
#include "core/commands/format_steps.h"
#include "core/commands/revisions.h"
#include "core/edit/block_path.h"
#include "core/style/overlay.h"
#include "core/style/resolver.h"

#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace de {

namespace {

// `now` with what belongs to the text and not to its look.
RunProps withOwn(RunProps now, const RunProps& own) {
    now.language = own.language;
    now.languageEastAsia = own.languageEastAsia;
    now.languageComplex = own.languageComplex;
    now.rightToLeft = own.rightToLeft;
    now.noSpellCheck = own.noSpellCheck;
    now.symbolFont = own.symbolFont;
    now.unknown = own.unknown;
    return now;
}

// What a paragraph gets, and the direct formatting that text in it then has.
struct Format {
    std::function<ParagraphProps(const ParagraphProps&)> paragraph;
    std::function<RunProps(const Ref<ParagraphProps>&, const TablePlace&)> text;
};

Transaction giveFormat(const EditContext& context, const Format& format) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    Revisions revisions(context);
    SharedProps withOneObject;
    std::unordered_map<const ParagraphProps*, SharedPatch> patches;
    std::vector<Ref<ParagraphProps>> held; // so that no address in the map comes to mean another object
    FormatSteps all;
    Transaction atCaret;
    const SelectedParagraphs selection(context.document, context.selection, *range);
    for (const Selected& selected : selection.all()) {
        const Paragraph& paragraph = *selected.paragraph;
        const bool isWhole =
            selected.isTouched && selected.begin == 0 && selected.end == paragraph.text.size();
        ParagraphAttrs attrs = attrsOf(paragraph);
        bool isChanged = false;
        if (isWhole)
            if (ParagraphProps now = format.paragraph(*paragraph.props); now != *paragraph.props) {
                attrs = revisions.formatted(context.document, paragraph, withOneObject(std::move(now)));
                isChanged = true;
            }
        SharedPatch* patched = nullptr;
        // The parts of a table style differ from cell to cell, so each paragraph in a table has its own.
        if (const auto known = patches.find(attrs.props.get());
            known != patches.end() && !selected.place.table) {
            patched = &known->second;
        } else {
            held.push_back(attrs.props);
            const auto change = [text = format.text(attrs.props, selected.place)](const RunProps& old) {
                return withOwn(text, old);
            };
            patched = &patches.insert_or_assign(attrs.props.get(), SharedPatch(change)).first->second;
        }
        const bool isCaret = range->isEmpty();
        if (selected.hasMark || (isCaret && paragraph.text.empty()))
            if (const Ref<RunProps>& mark = (*patched)(paragraph.mark.props); mark != paragraph.mark.props) {
                attrs.mark = revisions.formatted(context.document, paragraph, mark);
                isChanged = true;
            }
        std::vector<Step> steps;
        if (isCaret && (context.typingProps || !paragraph.text.empty()))
            atCaret.typingProps = (*patched)(
                context.typingProps
                    ? context.typingProps
                    : newRunAt(paragraph, range->from.offset, range->from.offset, context.tracking).props);
        else if (!isCaret)
            formatText(steps, selected, *patched, revisions);
        if (isChanged)
            steps.emplace_back(SetBlockAttrs{paragraph.id, attrs});
        all.add(selected, std::move(steps));
    }
    Transaction result = withSelection(context, std::move(all).all(), UndoLabel::CharacterFormat);
    result.typingProps = atCaret.typingProps;
    return result;
}

} // namespace

CopiedFormat copyFormat(const EditContext& context) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    const SelectedParagraphs selection(context.document, context.selection, *range);
    const Selected& first = selection.all().front();
    CopiedFormat result{{}, *first.paragraph->props};
    StyleResolver resolver;
    bool isTaken = false;
    const auto take = [&](const Selected& selected, const Ref<RunProps>& direct) {
        result.text = *resolver.run(context.document, selected.paragraph->props, direct, selected.place);
        isTaken = true;
        return false; // the first is enough
    };
    eachLook(context, *range, selection, take);
    if (!isTaken) // only ends of paragraphs that have text
        eachLook(context, {range->from, range->from}, selection, take);
    return result;
}

Transaction pasteFormat(const EditContext& context, const CopiedFormat& copied) {
    StyleResolver resolver;
    CopiedFormat format = copied;
    const auto isGone = [&](const std::optional<StyleId>& style) {
        return style && !context.document.styles->find(*style);
    };
    if (isGone(format.text.style))
        format.text.style.reset();
    if (isGone(format.paragraph.style))
        format.paragraph.style.reset();
    if (const std::optional<NumId>& list = format.paragraph.numbering;
        list && *list != NumId{} && !context.document.numbering->findInstance(*list)) {
        format.paragraph.numbering.reset();
        format.paragraph.numberingLevel.reset();
    }
    return giveFormat(context, {[&](const ParagraphProps& old) {
                                    ParagraphProps now = format.paragraph;
                                    now.unknown = old.unknown;
                                    return now;
                                },
                                [&](const Ref<ParagraphProps>& paragraph, const TablePlace& place) {
                                    const auto lookWith = [&](RunProps direct) {
                                        return *resolver.run(
                                            context.document, paragraph,
                                            std::make_shared<const RunProps>(std::move(direct)), place);
                                    };
                                    RunProps styled;
                                    if (lookWith({}).style != format.text.style)
                                        styled.style = format.text.style;
                                    RunProps now = format.text;
                                    keepDifferent(now, lookWith(styled));
                                    now.style = styled.style;
                                    return now;
                                }});
}

Transaction clearFormat(const EditContext& context) {
    return giveFormat(context, {[](const ParagraphProps& old) {
                                    ParagraphProps now;
                                    now.style = old.style;
                                    now.numbering = old.numbering;
                                    now.numberingLevel = old.numberingLevel;
                                    now.rightToLeft = old.rightToLeft;
                                    now.unknown = old.unknown;
                                    return now;
                                },
                                [](const Ref<ParagraphProps>& /*paragraph*/, const TablePlace& /*place*/) {
                                    return RunProps{};
                                }});
}

} // namespace de
