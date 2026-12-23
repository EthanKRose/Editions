#include "core/commands/styles.h"

#include "core/base/document_limits.h"
#include "core/commands/draft.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"
#include "core/text/graphemes.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

Error refusal(const char* message, const StyleId& style) {
    return {ErrorCode::InvalidArgument, message, style};
}

// --- What a style may be

// How many steps it is from a style to one that it is based on, 0 for itself. Nothing if it is not, or beyond
// the limit for chains, which also ends any circle.
std::optional<std::size_t> stepsTo(const StyleSheet& sheet, std::optional<StyleId> from, const StyleId& end) {
    for (std::size_t steps = 0; from && steps <= DocumentLimits().styleChain; ++steps) {
        if (*from == end)
            return steps;
        const Ref<Style> style = sheet.find(*from);
        from = style ? style->basedOn : std::nullopt;
    }
    return {};
}

std::size_t chainLength(const StyleSheet& sheet, const StyleId& from) {
    std::size_t result = 0;
    std::optional<StyleId> at = from;
    while (at && result <= DocumentLimits().styleChain) {
        const Ref<Style> style = sheet.find(*at);
        at = style ? style->basedOn : std::nullopt;
        ++result;
    }
    return result;
}

// Whether the sheet can have the style. `old` is what it is now, or null for a new one.
Result<void> check(const StyleSheet& sheet, const Style& style, const Style* old) {
    if (!old || style.name != old->name) {
        if (style.name.empty())
            return refusal("a style needs a name", style.id);
        const std::u16string name = upperCase(style.name).text;
        for (const Ref<Style>& each : sheet.styles)
            if (each.get() != old && upperCase(each->name).text == name)
                return refusal("there is another style with this name", each->id);
    }
    if (style.basedOn && (!old || style.basedOn != old->basedOn)) {
        const Ref<Style> base = sheet.find(*style.basedOn);
        if (!base || base->kind != style.kind)
            return refusal("there is no such style to be based on", *style.basedOn);
        if (old && stepsTo(sheet, style.basedOn, style.id))
            return refusal("a style cannot be based on itself", style.id);
        std::size_t below = 0; // the longest chain of styles that are based on this one
        if (old)
            for (const Ref<Style>& each : sheet.styles)
                below = std::max(below, stepsTo(sheet, each->id, style.id).value_or(0));
        if (chainLength(sheet, base->id) + below >= DocumentLimits().styleChain)
            return Error{ErrorCode::LimitExceeded, "styles based on one another: at most 64", base->id};
    }
    if (style.next && (!old || style.next != old->next)) {
        const Ref<Style> next = sheet.find(*style.next);
        if (style.kind != StyleKind::Paragraph || !next || next->kind != StyleKind::Paragraph)
            return refusal("there is no such style for the next paragraph", *style.next);
    }
    return {};
}

// An ID made from the letters and digits of the name that are ASCII. It differs from all others in more than
// case.
StyleId newId(const StyleSheet& sheet, std::u16string_view name) {
    const auto isDigit = [](char16_t unit) { return unit >= u'0' && unit <= u'9'; };
    const auto isLetter = [](char16_t unit) { return (unit | 0x20U) >= u'a' && (unit | 0x20U) <= u'z'; };
    StyleId base;
    for (const char16_t unit : name)
        if (isDigit(unit) || isLetter(unit))
            base += static_cast<char>(unit);
    if (base.empty())
        base = "Style";
    const auto isTaken = [&sheet](const StyleId& id) {
        return std::ranges::any_of(sheet.styles, [&id](const Ref<Style>& each) {
            return std::ranges::equal(each->id, id, [](char a, char b) {
                const auto folded = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : +c; };
                return folded(a) == folded(b);
            });
        });
    };
    StyleId result = base;
    for (std::size_t number = 2; isTaken(result); ++number)
        result = base + std::to_string(number);
    return result;
}

// What a user gives to a style, taken over into another version of it.
void take(Style& style, const Style& from) {
    style.name = legalText(from.name);
    style.basedOn = from.basedOn;
    style.next = from.next;
    style.hidden = from.hidden;
    style.quickStyle = from.quickStyle;
    style.priority = from.priority;
    // The look of a style names none itself.
    if (*from.paragraph != *style.paragraph) {
        ParagraphProps paragraph = *from.paragraph;
        paragraph.style.reset();
        style.paragraph = shared(std::move(paragraph));
    }
    if (*from.run != *style.run) {
        RunProps run = *from.run;
        run.style.reset();
        style.run = shared(std::move(run));
    }
}

Transaction withSheet(const EditContext& context, StyleSheet sheet, UndoLabel label) {
    return {{SetPart{shared(std::move(sheet))}}, context.selection, label};
}

// --- Deleting

// Puts the base of a style in its place, wherever a document refers to it. What does not is shared.
class Replacement {
public:
    Replacement(const Style& style, std::optional<StyleId> base)
        : old_(style.id), kind_(style.kind), base_(std::move(base)) {}

    Ref<RunProps> replaced(const Ref<RunProps>& props) {
        return props && kind_ == StyleKind::Character ? replacedIn(props, runProps_) : props;
    }
    Ref<ParagraphProps> replaced(const Ref<ParagraphProps>& props) {
        return props && kind_ == StyleKind::Paragraph ? replacedIn(props, paragraphProps_) : props;
    }
    // Null if nothing in the paragraph refers to the style.
    Ref<Paragraph> replaced(const Paragraph& paragraph) {
        ParagraphAttrs attrs = attrsOf(paragraph);
        attrs.props = replaced(attrs.props);
        attrs.propsChange = replacedOld(attrs.propsChange);
        attrs.mark.props = replaced(attrs.mark.props);
        attrs.mark.marks = replaced(attrs.mark.marks);
        const std::optional<InlineSlice> content =
            replaced(paragraph.text, paragraph.runs, paragraph.objects);
        if (!content && attrs.props == paragraph.props && attrs.propsChange == paragraph.propsChange &&
            attrs.mark.props == paragraph.mark.props && attrs.mark.marks == paragraph.mark.marks)
            return nullptr;
        Paragraph result = paragraph;
        setAttrs(result, attrs);
        if (content) {
            result.runs = content->runs;
            result.objects = content->objects;
        }
        return shared(std::move(result));
    }
    void replaceIn(std::optional<StyleId>& style) const {
        if (style == old_)
            style = base_;
    }
    template <class Owner> void replaceLook(Owner& owner) { // of a style, a part of one, or a list level
        owner.paragraph = replaced(owner.paragraph);
        owner.run = replaced(owner.run);
    }

private:
    template <class Props>
    Ref<Props> replacedIn(const Ref<Props>& props, std::unordered_map<const Props*, Ref<Props>>& known) {
        if (props->style != old_)
            return props;
        Ref<Props>& result = known[props.get()]; // so that what shares its look goes on doing so
        if (!result) {
            Props now = *props;
            now.style = base_;
            result = shared(std::move(now));
        }
        return result;
    }
    template <class Props> Ref<PropsChange<Props>> replacedOld(const Ref<PropsChange<Props>>& change) {
        if (!change || replaced(change->old) == change->old)
            return change;
        return shared(PropsChange<Props>{change->info, replaced(change->old)});
    }
    Ref<RevisionMarks> replaced(const Ref<RevisionMarks>& marks) {
        if (!marks || replacedOld(marks->formatted) == marks->formatted)
            return marks;
        RevisionMarks result = *marks;
        result.formatted = replacedOld(marks->formatted);
        return shared(std::move(result));
    }
    // Nothing if it stays as it is. Recurses with the nesting of fields, which is capped (SPEC 8.6).
    std::optional<InlineSlice> replaced(const std::u16string& text, const std::vector<Run>& runs,
                                        const std::vector<InlineObject>& objects) {
        if (kind_ != StyleKind::Character)
            return {};
        InlineSlice result{text, {}, objects};
        bool isChanged = false;
        std::uint32_t start = 0;
        for (const Run& run : runs) {
            Run now = run;
            now.props = replaced(run.props);
            now.marks = replaced(run.marks);
            isChanged = isChanged || now.props != run.props || now.marks != run.marks;
            now.end = run.end - std::exchange(start, run.end);
            appendRuns(result.runs, {now});
        }
        for (InlineObject& object : result.objects) {
            const auto* held = std::get_if<Ref<Field>>(&object);
            if (!held)
                continue;
            const Field& old = **held;
            std::optional<InlineSlice> saved = replaced(old.cached.text, old.cached.runs, old.cached.objects);
            const Ref<RunProps> props = replaced(old.props);
            if (!saved && props == old.props)
                continue;
            Field field = old;
            field.props = props;
            if (saved)
                field.cached = *std::move(saved);
            object = shared(std::move(field));
            isChanged = true;
        }
        return isChanged ? std::optional(std::move(result)) : std::nullopt;
    }

    const StyleId& old_;
    StyleKind kind_;
    std::optional<StyleId> base_;
    std::unordered_map<const RunProps*, Ref<RunProps>> runProps_;
    std::unordered_map<const ParagraphProps*, Ref<ParagraphProps>> paragraphProps_;
};

// The sheet without the style.
StyleSheet sheetWithout(const StyleSheet& sheet, const StyleId& id, Replacement& replacement) {
    StyleSheet result = sheet;
    std::erase_if(result.styles, [&id](const Ref<Style>& each) { return each->id == id; });
    for (Ref<Style>& each : result.styles) {
        Style style = *each;
        replacement.replaceIn(style.basedOn);
        if (style.basedOn == style.id) // they were in a circle
            style.basedOn.reset();
        replacement.replaceIn(style.next);
        if (style.link == id)
            style.link.reset();
        replacement.replaceLook(style);
        std::ranges::for_each(style.parts, [&](TablePartStyle& part) { replacement.replaceLook(part); });
        if (style != *each)
            each = shared(std::move(style));
    }
    return result;
}

Numbering numberingWithout(const Numbering& numbering, const StyleId& id, Replacement& replacement) {
    Numbering result = numbering;
    const auto replaceIn = [&](NumberingLevel& level) {
        if (level.paragraphStyle == id)
            level.paragraphStyle.reset(); // the base has numbers of its own, or none
        replacement.replaceLook(level);
    };
    for (AbstractNumbering& each : result.abstracts)
        std::ranges::for_each(each.levels, replaceIn);
    for (NumberingInstance& each : result.instances)
        for (LevelOverride& level : each.overrides)
            if (level.definition)
                replaceIn(*level.definition);
    return result;
}

} // namespace

Result<Transaction> createStyle(const EditContext& context, const Style& style) {
    if (style.kind != StyleKind::Paragraph && style.kind != StyleKind::Character)
        return refusal("only paragraph and character styles can be created", style.id);
    StyleSheet sheet = *context.document.styles;
    Style added;
    added.kind = style.kind;
    added.custom = true;
    take(added, style);
    if (const Result<void> checked = check(sheet, added, nullptr); !checked.ok())
        return checked.error();
    added.id = newId(sheet, added.name);
    sheet.styles.push_back(shared(std::move(added)));
    return withSheet(context, std::move(sheet), UndoLabel::CreateStyle);
}

Result<Transaction> changeStyle(const EditContext& context, const Style& style) {
    StyleSheet sheet = *context.document.styles;
    const auto place =
        std::ranges::find(sheet.styles, style.id, [](const Ref<Style>& each) { return each->id; });
    if (place == sheet.styles.end() ||
        ((*place)->kind != StyleKind::Paragraph && (*place)->kind != StyleKind::Character))
        return refusal("there is no such paragraph or character style", style.id);
    const Style& old = **place;
    Style now = old;
    take(now, style);
    if (now == old)
        return Transaction{};
    if (!old.custom && now.name != old.name)
        return refusal("a built-in style keeps its name", style.id);
    if (const Result<void> checked = check(sheet, now, &old); !checked.ok())
        return checked.error();
    *place = shared(std::move(now));
    return withSheet(context, std::move(sheet), UndoLabel::ChangeStyle);
}

Result<Transaction> deleteStyle(const EditContext& context, const StyleId& id) {
    const Document& document = context.document;
    const Ref<Style> style = document.styles->find(id);
    if (!style || (style->kind != StyleKind::Paragraph && style->kind != StyleKind::Character))
        return refusal("there is no such paragraph or character style", id);
    if (!style->custom || style->isDefault)
        return refusal("a built-in style cannot be deleted", id);
    const Ref<Style> base = style->basedOn ? document.styles->find(*style->basedOn) : nullptr;
    const bool hasBase = base && base != style && base->kind == style->kind;
    Replacement replacement(*style, hasBase ? std::optional(base->id) : std::nullopt);

    Transaction result =
        withSheet(context, sheetWithout(*document.styles, id, replacement), UndoLabel::DeleteStyle);
    if (context.typingProps)
        result.typingProps = replacement.replaced(context.typingProps);
    Numbering numbering = numberingWithout(*document.numbering, id, replacement);
    if (numbering != *document.numbering)
        result.steps.emplace_back(SetPart{shared(std::move(numbering))});
    for (const Ref<Story>& story : document.stories->all()) {
        std::map<BlockId, Ref<Paragraph>> changed;
        walk(story->blocks, [&](BlockId block, const Paragraph* paragraph) {
            if (Ref<Paragraph> now = paragraph ? replacement.replaced(*paragraph) : nullptr)
                changed.emplace_hint(changed.end(), block, std::move(now));
        });
        if (std::optional<BlockList> blocks = withParagraphs(story->blocks, changed)) {
            Story now = *story;
            now.blocks = *std::move(blocks);
            result.steps.emplace_back(SetPart{SetStory{shared(std::move(now))}});
        }
    }
    return result;
}

} // namespace de
