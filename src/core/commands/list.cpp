#include "core/commands/list.h"

#include "core/commands/draft.h"
#include "core/commands/format_steps.h"
#include "core/style/list_level.h"
#include "core/style/numbering.h"
#include "core/style/resolver.h"
#include "core/style/style_index.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace de {

namespace {

struct ListPlace {
    NumId list; // 0: in no list
    std::uint32_t level = 0;
};

// The list that a paragraph is in, by its own properties or by its style's.
// shortcut: not by the style of a table around it, which hardly ever names a list; pass the TablePlace here
// if one does.
ListPlace placeOf(StyleResolver& resolver, const Document& document, const Ref<ParagraphProps>& props) {
    const Ref<ParagraphProps> effective = resolver.paragraph(document, props);
    return {effective->numbering.value_or(NumId{}), effective->numberingLevel.value_or(0)};
}

ParagraphProps inList(const Paragraph& paragraph, const ListPlace& place) {
    ParagraphProps result = *paragraph.props;
    result.numbering = place.list;
    result.numberingLevel = place.level;
    result.indentStart.reset();
    result.indentFirstLine.reset();
    return result;
}

// The definition of a new list with nine levels, each half an inch further in than the one above.
AbstractNumbering defaultDefinition(AbstractNumId id, ListKind kind) {
    constexpr NumberFormat formats[] = {NumberFormat::Decimal, NumberFormat::LowerLetter,
                                        NumberFormat::LowerRoman};
    constexpr char16_t bullets[] = {u'\u2022', u'\u25E6', u'\u25AA'};
    constexpr int startTwips[] = {360, 792, 1224, 1728, 2232, 2736, 3240, 3744, 4320};
    constexpr int hangingTwips[] = {360, 432, 504, 648, 792, 936, 1080, 1224, 1440};
    AbstractNumbering result;
    result.id = id;
    for (std::uint32_t i = 0; i <= maxListLevel; ++i) {
        NumberingLevel level;
        level.level = i;
        if (kind == ListKind::Bulleted) {
            level.format = NumberFormat::Bullet;
            level.text = bullets[i % 3];
        } else if (kind == ListKind::Numbered) {
            level.format = formats[i % 3];
            level.text = {u'%', static_cast<char16_t>(u'1' + i), u'.'};
        } else {
            for (std::uint32_t each = 0; each <= i; ++each)
                level.text += {u'%', static_cast<char16_t>(u'1' + each), u'.'};
        }
        ParagraphProps indents;
        indents.indentStart = fromPoints(36) * (static_cast<Emu>(i) + 1);
        indents.indentFirstLine = -fromPoints(18);
        if (kind == ListKind::Multilevel) { // room for its numbers
            indents.indentStart = fromTwips(startTwips[i]);
            indents.indentFirstLine = -fromTwips(hangingTwips[i]);
        }
        level.paragraph = std::make_shared<const ParagraphProps>(std::move(indents));
        result.levels.push_back(std::move(level));
    }
    return result;
}

// The properties without the list, or nothing if the paragraph is in none.
std::optional<ParagraphProps> withoutList(StyleResolver& resolver, const Document& document,
                                          const Paragraph& paragraph) {
    if (placeOf(resolver, document, paragraph.props).list == NumId{})
        return {};
    ParagraphProps result = *paragraph.props;
    result.numbering.reset();
    result.numberingLevel.reset();
    if (placeOf(resolver, document, std::make_shared<const ParagraphProps>(result)).list != NumId{})
        result.numbering = NumId{}; // the style names a list as well
    return result;
}

} // namespace

std::optional<ParagraphProps> withoutList(const Document& document, const Paragraph& paragraph) {
    StyleResolver resolver;
    return withoutList(resolver, document, paragraph);
}

std::optional<ParagraphProps> outdented(const Document& document, const Paragraph& paragraph) {
    StyleResolver resolver;
    const ListPlace now = placeOf(resolver, document, paragraph.props);
    if (now.list == NumId{} || now.level == 0)
        return withoutList(resolver, document, paragraph);
    return inList(paragraph, {now.list, std::min(now.level, maxListLevel) - 1});
}

Result<Transaction> setList(const EditContext& context, NumId list) {
    const Document& document = context.document;
    StyleResolver resolver;
    if (list == NumId{})
        return changeParagraphs(context, UndoLabel::List,
                                [&](const Paragraph& paragraph, const TablePlace& /*place*/) {
                                    return withoutList(resolver, document, paragraph);
                                });
    if (!document.numbering->findInstance(list))
        return Error{ErrorCode::InvalidArgument, "there is no such list", std::to_string(list.value)};
    return changeParagraphs(
        context, UndoLabel::List,
        [&](const Paragraph& paragraph, const TablePlace& /*place*/) -> std::optional<ParagraphProps> {
            const ListPlace now = placeOf(resolver, document, paragraph.props);
            if (now.list == list)
                return {};
            return inList(paragraph, {list, now.level});
        });
}

Transaction startList(const EditContext& context, ListKind kind) {
    const Document& document = context.document;
    const std::optional<Range> range =
        rangeBetween(document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    StyleResolver resolver;
    ListKinds kinds(document);
    const auto isOfKind = [&](const ListPlace& place) {
        ParagraphProps props;
        props.numbering = place.list;
        props.numberingLevel = place.level;
        return kinds.of(props) == kind;
    };

    ListPlace target = placeOf(resolver, document, findParagraph(document, range->from.block)->props);
    if (!isOfKind(target)) {
        const Ref<Paragraph> previous = previousSibling(document, range->from.block);
        target = previous ? placeOf(resolver, document, previous->props) : ListPlace();
    }
    const bool isNew = !isOfKind(target);
    if (isNew)
        target = {context.ids.next<NumId>(), 0};

    Transaction result = changeParagraphs(
        context, UndoLabel::List,
        [&](const Paragraph& paragraph, const TablePlace& /*place*/) -> std::optional<ParagraphProps> {
            const ListPlace now = placeOf(resolver, document, paragraph.props);
            if (now.list == target.list)
                return {};
            const bool isItem = now.list != NumId{};
            return inList(paragraph, {target.list, isItem ? now.level : target.level});
        });
    if (isNew) {
        Numbering numbering = *document.numbering;
        const auto abstractId = context.ids.next<AbstractNumId>();
        numbering.abstracts.push_back(defaultDefinition(abstractId, kind));
        numbering.instances.push_back({target.list, abstractId, {}});
        result.steps.insert(result.steps.begin(),
                            SetPart{std::make_shared<const Numbering>(std::move(numbering))});
    }
    return result;
}

Transaction changeListLevel(const EditContext& context, int by) {
    StyleResolver resolver;
    return changeParagraphs(
        context, UndoLabel::List,
        [&](const Paragraph& paragraph, const TablePlace& /*place*/) -> std::optional<ParagraphProps> {
            const ListPlace now = placeOf(resolver, context.document, paragraph.props);
            const std::int64_t level =
                std::clamp<std::int64_t>(std::int64_t{now.level} + by, 0, std::int64_t{maxListLevel});
            if (now.list == NumId{} || level == std::int64_t{now.level})
                return {};
            return inList(paragraph, {now.list, static_cast<std::uint32_t>(level)});
        });
}

Transaction changeIndent(const EditContext& context, int by) {
    constexpr Emu widest = fromPoints(22.0 * 72); // of a page in Word
    StyleResolver resolver;
    return changeParagraphs(
        context, UndoLabel::ParagraphFormat,
        [&](const Paragraph& paragraph, const TablePlace& place) -> std::optional<ParagraphProps> {
            const Ref<ParagraphProps> now = resolver.paragraph(context.document, paragraph.props, place);
            const Emu start = now->indentStart.value_or(0);
            if (const NumId list = now->numbering.value_or(NumId{}); list != NumId{}) {
                const std::uint32_t level = now->numberingLevel.value_or(0);
                const auto next = static_cast<std::uint32_t>(
                    std::clamp<std::int64_t>(std::int64_t{level} + by, 0, std::int64_t{maxListLevel}));
                return next == level ? std::nullopt : std::optional(inList(paragraph, {list, next}));
            }
            ParagraphProps moved = *paragraph.props;
            // One that stands outside of the text or the page already goes no farther.
            moved.indentStart =
                std::clamp(start + by * fromPoints(36), std::min<Emu>(start, 0), std::max(start, widest));
            return moved.indentStart == start ? std::nullopt : std::optional(moved);
        });
}

bool startsListItem(const Document& document, const Selection& selection) {
    const std::optional<Range> range = rangeBetween(document, selection.anchor, selection.head);
    if (!range)
        return false;
    const Ref<Paragraph> paragraph = findParagraph(document, range->from.block);
    for (std::uint32_t offset = 0; offset < range->from.offset; ++offset)
        if (markerAt(*paragraph, offset) == MarkerRole::None)
            return false;
    StyleResolver resolver;
    return placeOf(resolver, document, paragraph->props).list != NumId{};
}

bool touchesListItems(const Document& document, const Selection& selection) {
    const std::optional<Range> range = rangeBetween(document, selection.anchor, selection.head);
    if (!range || selection.anchor.block == selection.head.block)
        return false;
    StyleResolver resolver;
    int items = 0;
    const SelectedParagraphs selected(document, selection, *range);
    return std::ranges::any_of(selected.all(), [&](const Selected& each) {
        items += each.isTouched && placeOf(resolver, document, each.paragraph->props).list != NumId{} ? 1 : 0;
        return items > 1;
    });
}

std::optional<ListKind> ListKinds::of(const ParagraphProps& props) {
    const NumId list = props.numbering.value_or(NumId{});
    const ListLevel* found = levels_.find(list, props.numberingLevel.value_or(0));
    if (!found || !found->level)
        return {};
    if (found->level->format == NumberFormat::Bullet)
        return ListKind::Bulleted;
    const ListLevel* second = levels_.find(list, 1);
    const bool showsFirst =
        second && second->level && second->level->text.find(u"%1") != std::u16string::npos;
    return showsFirst ? ListKind::Multilevel : ListKind::Numbered;
}

} // namespace de
