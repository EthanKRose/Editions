#include "core/commands/sections.h"

#include "core/commands/accept_changes.h"
#include "core/commands/bookmark_names.h"
#include "core/commands/draft.h"

#include "core/commands/revisions.h"
#include "core/commands/slice_renewal.h"
#include "core/derived/field_instruction.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"
#include "core/style/overlay.h"
#include "core/style/stylesheet.h"

#include <algorithm>
#include <array>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>

namespace de {

namespace {

using StoryField = std::optional<StoryId> SectionProps::*;

constexpr std::array<StoryField, 6> storyFields{&SectionProps::headerDefault, &SectionProps::headerFirst,
                                                &SectionProps::headerEven,    &SectionProps::footerDefault,
                                                &SectionProps::footerFirst,   &SectionProps::footerEven};

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

// Null if the kind is none for headers and footers.
StoryField fieldOf(StoryKind kind, PagePart part) {
    if (kind != StoryKind::Header && kind != StoryKind::Footer)
        return nullptr;
    return storyFields.at(static_cast<std::size_t>(part) + (kind == StoryKind::Footer ? 3U : 0U));
}

bool names(const SectionProps& section, StoryId story) {
    return std::ranges::any_of(storyFields,
                               [&](StoryField field) { return section.*field == std::optional(story); });
}

// What a section shows, by its own properties and those of the sections before it.
std::optional<StoryId> shownIn(const std::vector<SectionEnd>& sections, std::size_t index, StoryField field) {
    for (std::size_t i = index + 1; i-- > 0;)
        if ((*sections[i].props).*field)
            return (*sections[i].props).*field;
    return {};
}

bool isLinked(const std::vector<SectionEnd>& sections, std::size_t index, StoryField field) {
    const std::optional<StoryId>& own = (*sections[index].props).*field;
    return index > 0 && (!own || own == shownIn(sections, index - 1, field));
}

// The section with the changed properties as the policy says. Which headers there are is no part of a record.
SectionProps recorded(Revisions& revisions, const SectionProps& old, SectionProps now) {
    if (!revisions.isOn() || now == old)
        return now;
    SectionProps first = old.propsChange ? *old.propsChange->old : old;
    first.propsChange = nullptr;
    SectionProps rejected = first;
    SectionProps plain = now;
    plain.propsChange = nullptr;
    for (const StoryField field : storyFields) {
        first.*field = std::nullopt;
        rejected.*field = now.*field;
    }
    now.propsChange = rejected == plain
                          ? nullptr
                          : shared(PropsChange<SectionProps>{revisions.info(), shared(std::move(first))});
    return now;
}

Step stepFor(const Document& document, const SectionEnd& section, SectionProps now) {
    if (section.paragraph == BlockId{})
        return SetPart{shared(std::move(now))};
    const Ref<Paragraph> paragraph = findParagraph(document, section.paragraph);
    ParagraphMark mark = paragraph->mark;
    mark.sectionBreak = shared(std::move(now));
    return SetBlockAttrs{paragraph->id, ParagraphAttrs{paragraph->props, paragraph->propsChange, mark}};
}

// The numbers of the sections, from the first to behind the last. None if the one asked for is not there.
std::pair<std::size_t, std::size_t> touched(const EditContext& context, SectionScope scope,
                                            std::optional<std::size_t> section, std::size_t count) {
    if (scope == SectionScope::Document)
        return {0, count};
    if (section)
        return *section < count ? std::pair(*section, *section + 1) : std::pair(count, count);
    const std::size_t anchor = sectionAt(context.document, context.selection.anchor);
    const std::size_t head = sectionAt(context.document, context.selection.head);
    return {std::min(anchor, head), std::max(anchor, head) + 1};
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

bool isEndDeleted(const Document& document, const SectionEnd& section) {
    const Ref<Paragraph> paragraph = findParagraph(document, section.paragraph); // none for the last one
    return paragraph && paragraph->mark.marks && paragraph->mark.marks->deleted;
}

Error refusal(const char* message, const char* action) {
    return {ErrorCode::InvalidArgument, message, action};
}

Selection caretIn(const Story& story) { return {startOf(story), startOf(story)}; }

// An empty header or footer. Its paragraph has the style that Word has for it, if the document does.
Ref<Story> emptyStory(const Document& document, StoryKind kind, IdSource& ids) {
    Paragraph paragraph;
    paragraph.id = ids.next<BlockId>();
    for (const Ref<Style>& style : document.styles->styles) {
        if (style->kind != StyleKind::Paragraph ||
            foldedName(style->name) != (kind == StoryKind::Header ? u"header" : u"footer"))
            continue;
        ParagraphProps props;
        props.style = style->id;
        paragraph.props = shared(std::move(props));
        break;
    }
    return shared(
        Story{ids.next<StoryId>(), kind, BlockList(std::vector<Block>{shared(std::move(paragraph))}), {}});
}

} // namespace

std::vector<SectionEnd> sectionsOf(const Document& document) {
    std::vector<SectionEnd> result;
    walk(document.stories->body()->blocks, [&result](BlockId id, const Paragraph* paragraph) {
        if (paragraph && paragraph->mark.sectionBreak)
            result.push_back({id, paragraph->mark.sectionBreak});
    });
    result.push_back({{}, document.finalSection});
    return result;
}

std::size_t sectionAt(const Document& document, Position at) {
    const std::optional<BlockPath> path = findNode(document, at.block);
    const StoryId story = path ? path->story->id : StoryId{};
    const auto isPlace = [&](BlockId id, const Paragraph& paragraph) {
        return id == at.block || std::ranges::any_of(paragraph.objects, [story](const InlineObject& object) {
                   const auto* note = std::get_if<Ref<NoteRef>>(&object);
                   return note && (*note)->story == story;
               });
    };
    std::size_t section = 0;
    std::optional<std::size_t> result;
    walk(document.stories->body()->blocks, [&](BlockId id, const Paragraph* paragraph) {
        if (!paragraph || result)
            return;
        const Ref<SectionProps>& end = paragraph->mark.sectionBreak;
        if (isPlace(id, *paragraph) || (end && names(*end, story)))
            result = section;
        section += end ? 1U : 0U;
    });
    return result.value_or(section);
}

void Draft::keepHeaders(bool isRejecting) {
    if (!losesSection_)
        return;
    const std::vector<SectionEnd> old = sectionsOf(before_);
    std::vector<SectionEnd> now = sectionsOf(document_);
    std::set<BlockId> left;
    std::set<StoryId> named;
    for (const SectionEnd& section : now) {
        if (const std::optional<BlockId> end = sectionEndOf(section.paragraph))
            left.insert(*end);
        for (const StoryField field : storyFields)
            if (const std::optional<StoryId>& own = (*section.props).*field)
                named.insert(*own);
    }

    // What sections show, and whether a tracked new section that went has named it.
    struct Shown {
        std::optional<StoryId> story;
        bool isFromNew = false;
    };
    using AllShown = std::array<Shown, storyFields.size()>;
    const auto pass = [](AllShown& shown, const SectionProps& section, bool isNew) {
        for (std::size_t i = 0; i < storyFields.size(); ++i)
            if (section.*storyFields.at(i))
                shown.at(i) = {section.*storyFields.at(i), isNew};
    };
    // For each section that is left what the one before it showed, and the same in their order.
    std::unordered_map<BlockId, std::size_t> numbers;
    std::vector<AllShown> shownBefore;
    AllShown shown;
    for (const SectionEnd& section : old) {
        const bool isLeft = left.contains(section.paragraph);
        if (isLeft) {
            numbers.emplace(section.paragraph, shownBefore.size());
            shownBefore.push_back(shown);
        }
        const Ref<RevisionMarks> marks =
            isLeft ? nullptr : findParagraph(before_, section.paragraph)->mark.marks;
        pass(shown, *section.props, marks && marks->inserted);
    }

    // New sections come behind those that went in their place.
    std::size_t next = 0;
    bool isBehindNew = false;
    AllShown wanted;
    std::array<std::optional<StoryId>, storyFields.size()> inherited;
    for (SectionEnd& section : now) {
        const std::optional<BlockId> end = sectionEndOf(section.paragraph);
        const auto number = end ? numbers.find(*end) : numbers.end();
        if (!isBehindNew && next < shownBefore.size())
            wanted = shownBefore[next];
        isBehindNew = number == numbers.end();
        next = isBehindNew ? next : number->second + 1;
        pass(wanted, *section.props, false);

        // With tracking on, a section that goes when changes are accepted counts as if they were rejected:
        // only that can give back its text.
        const bool isRestored = isRejecting || (rejectsOwnMark_ && isEndDeleted(document_, section));
        SectionProps props = *section.props;
        for (std::size_t i = 0; i < storyFields.size(); ++i) {
            std::optional<StoryId>& own = props.*storyFields.at(i);
            // It did not show what a tracked insertion has named, so that is kept only if it would be lost.
            if (const auto& [story, isFromNew] = wanted.at(i);
                !own && story && story != inherited.at(i) &&
                !(isRestored && isFromNew && named.contains(*story)))
                own = story;
            if (own)
                inherited.at(i) = own;
        }
        if (props == *section.props)
            continue;
        section.props = shared(props);
        add(stepFor(document_, section, std::move(props)));
    }

    std::set<StoryId> unused;
    for (const SectionEnd& section : old)
        for (const StoryField field : storyFields)
            if (const std::optional<StoryId>& own = (*section.props).*field)
                unused.insert(*own);
    for (const SectionEnd& section : now)
        for (const SectionProps* props :
             {section.props.get(),
              section.props->propsChange ? section.props->propsChange->old.get() : nullptr})
            if (props)
                for (const StoryField field : storyFields)
                    if (const std::optional<StoryId>& own = props->*field)
                        unused.erase(*own);
    for (const StoryId id : unused)
        if (document_.stories->find(id))
            add(SetPart{RemoveStory{id}});
    before_ = document_;
    sectionEnds_.clear();
    losesSection_ = false;
}

std::size_t sectionLeft(const Draft& draft, const Document& before) {
    const std::vector<SectionEnd> sections = sectionsOf(draft.document());
    const SectionEnd& section = sections[sectionAt(draft.document(), draft.caret())];
    const std::vector<SectionEnd> old = sectionsOf(before);
    const auto found = std::ranges::find(old, draft.sectionEndOf(section.paragraph), &SectionEnd::paragraph);
    return static_cast<std::size_t>(std::min(found, old.end() - 1) - old.begin());
}

std::size_t Draft::placeNewSections(const Document& before, bool hasTextBefore, std::size_t behind) {
    const std::vector<SectionEnd> old = sectionsOf(before);
    const std::vector<SectionEnd> sections = sectionsOf(document_);
    std::set<BlockId> oldEnds;
    for (const SectionEnd& section : old)
        oldEnds.insert(section.paragraph);
    const auto isOld = [&](const SectionEnd& section) {
        const std::optional<BlockId> end = sectionEndOf(section.paragraph);
        return end && oldEnds.contains(*end);
    };
    std::size_t losing = 0;
    std::size_t first = 0;
    while (first < sections.size() && isOld(sections[first]))
        ++first;
    std::size_t end = first; // behind the new ones, which are all in one place
    while (end < sections.size() && !isOld(sections[end]))
        ++end;
    if (first == end)
        return losing;

    std::array<std::optional<StoryId>, storyFields.size()> shownThere; // before the edit, where they come
    for (std::size_t i = 0; i < storyFields.size(); ++i)
        shownThere.at(i) = shownIn(old, behind, storyFields.at(i));
    // Whether a section that went showed another one, which keepHeaders() would give to the first new one.
    const auto hasOtherGone = [&](StoryField field, const std::optional<StoryId>& shown) {
        for (std::size_t i = first; i < behind; ++i)
            if (const std::optional<StoryId>& own = (*old[i].props).*field; own && own != shown)
                return true;
        return first < behind && shownIn(old, first, field) != shown;
    };
    std::array<std::optional<StoryId>, storyFields.size()> moved; // from the first new one to the second
    for (std::size_t i = first; i < end; ++i) {
        SectionProps props = *findParagraph(document_, sections[i].paragraph)->mark.sectionBreak;
        bool isLosing = false;
        for (std::size_t j = 0; j < storyFields.size(); ++j) {
            const StoryField field = storyFields.at(j);
            std::optional<StoryId>& own = props.*field;
            const std::optional<StoryId>& shown = shownThere.at(j);
            // One that the text shows here anyway may stay named: that changes nothing.
            if (!((*old[behind].props).*field) && own != shown) {
                isLosing = isLosing || own;
                own.reset();
            }
            if (i == first) {
                if (own && (!hasTextBefore || own == shown))
                    continue;
                moved.at(j) = std::exchange(own, std::nullopt);
                if (shown && (first == 0 || shown != shownIn(sections, first - 1, field) ||
                              hasOtherGone(field, shown)))
                    own = shown;
            } else if (i == first + 1 && !own) {
                own = moved.at(j);
            }
        }
        losing += isLosing ? 1U : 0U;
        if (props != *sections[i].props)
            add(stepFor(document_, sections[i], std::move(props)));
    }
    return losing;
}

bool startsSection(const Document& document, Position at) {
    bool isStart = at.offset == 0;
    bool isBehindBreak = true;
    walk(document.stories->body()->blocks, [&](BlockId id, const Paragraph* paragraph) {
        if (id == at.block)
            isStart = isStart && isBehindBreak;
        if (paragraph)
            isBehindBreak = paragraph->mark.sectionBreak != nullptr;
    });
    return isStart;
}

// --- Properties

Transaction applySectionProps(const EditContext& context, const SectionPropsPatch& patch, SectionScope scope,
                              std::optional<std::size_t> section) {
    return applySectionProps(
        context, [&patch](const SectionProps& old) { return patch.applied(old); }, scope, section);
}

Transaction applySectionProps(const EditContext& context,
                              const std::function<SectionProps(const SectionProps&)>& changed,
                              SectionScope scope, std::optional<std::size_t> section) {
    const std::vector<SectionEnd> sections = sectionsOf(context.document);
    const auto [first, end] = touched(context, scope, section, sections.size());
    Revisions revisions(context);
    Transaction result{{}, context.selection, UndoLabel::SectionFormat};
    for (std::size_t i = first; i < end; ++i) {
        const SectionProps& old = *sections[i].props;
        SectionProps now = changed(old);
        for (const StoryField field : storyFields)
            now.*field = old.*field;
        if (now != old)
            result.steps.push_back(
                stepFor(context.document, sections[i], recorded(revisions, old, std::move(now))));
    }
    return result.steps.empty() ? Transaction{} : result;
}

SectionProps sectionLookOf(const EditContext& context, SectionScope scope,
                           std::optional<std::size_t> section) {
    const std::vector<SectionEnd> sections = sectionsOf(context.document);
    const auto [first, end] = touched(context, scope, section, sections.size());
    if (first == end)
        return {};
    SectionProps result = *sections[first].props;
    for (std::size_t i = first + 1; i < end; ++i)
        keepCommon(result, *sections[i].props);
    for (const StoryField field : storyFields)
        result.*field = std::nullopt;
    result.footnotes = {};
    result.unknown = {};
    result.propsChange = nullptr;
    return result;
}

Transaction setEvenAndOddHeaders(const EditContext& context, bool areDifferent) {
    DocSettings settings = *context.document.settings;
    if (settings.evenAndOddHeaders == areDifferent)
        return {};
    settings.evenAndOddHeaders = areDifferent;
    return {{SetPart{shared(std::move(settings))}}, context.selection, UndoLabel::HeaderFooter};
}

// --- Breaks

Result<Transaction> insertPageBreak(const EditContext& context) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    const Draft draft = replacedBy(context, *range, true, [](const Ref<RunProps>& /*look*/) {
        return InlineSlice{std::u16string(1, objectCharacter), {}, {shared(Break{BreakKind::Page})}};
    });
    if (!mayBreakAt(draft.document(), draft.caret().block, true))
        return refusal("a page can only end in the text of the body, not in a table", "insert a page break");
    return draft.finish(UndoLabel::InsertPageBreak);
}

Result<Transaction> insertSectionBreak(const EditContext& context) {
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
    if (next.start)
        next.start = SectionStart::NextPage; // also what it is if nothing is said
    next.pageNumberStart = std::nullopt;
    Revisions revisions(context);
    draft.add(stepFor(draft.document(), {before->id, {}}, *section.props));
    if (next != *section.props)
        draft.add(stepFor(draft.document(), section, recorded(revisions, *section.props, next)));
    draft.placeNewSections(context.document, true, behind);
    return draft.finish(UndoLabel::InsertSectionBreak);
}

// --- Headers and footers

std::optional<StoryId> headerFooterOf(const Document& document, std::size_t section, StoryKind kind,
                                      PagePart part) {
    const std::vector<SectionEnd> sections = sectionsOf(document);
    const StoryField field = fieldOf(kind, part);
    return field && section < sections.size() ? shownIn(sections, section, field) : std::nullopt;
}

bool isLinkedToPrevious(const Document& document, std::size_t section, StoryKind kind, PagePart part) {
    const std::vector<SectionEnd> sections = sectionsOf(document);
    const StoryField field = fieldOf(kind, part);
    return field && section < sections.size() && isLinked(sections, section, field);
}

Result<HeaderFooterEdit> editHeaderFooter(const EditContext& context, std::size_t section, StoryKind kind,
                                          PagePart part) {
    const Document& document = context.document;
    const std::vector<SectionEnd> sections = sectionsOf(document);
    const StoryField field = fieldOf(kind, part);
    if (!field || section >= sections.size())
        return refusal("there is no such header or footer", "edit a header or footer");
    const std::optional<StoryId> shown = shownIn(sections, section, field);
    const Ref<Story> old = shown ? document.stories->find(*shown) : nullptr;
    if (old && (*sections[section].props).*field == shown && !isLinked(sections, section, field))
        return HeaderFooterEdit{old->id, {{}, caretIn(*old)}};

    Transaction result{{}, {}, UndoLabel::HeaderFooter};
    std::vector<AnchorRecord> anchors;
    Ref<Story> story;
    if (old) {
        Document source = document;
        acceptChanges(source);
        BookmarkNames names(document, context.wallClock);
        PreparedSlice copy = renewSlice(source, *source.stories->find(old->id), document, Sections::Nowhere,
                                        kind, context.ids, names);
        result.steps = std::move(copy.definitions);
        anchors = std::move(copy.anchors);
        story = shared(Story{context.ids.next<StoryId>(), kind, BlockList(copy.blocks), {}});
    } else {
        story = emptyStory(document, kind, context.ids);
    }
    result.selectionAfter = caretIn(*story);
    result.steps.emplace_back(SetPart{SetStory{story}});
    // Sections that name the old story themselves are linked just as well, and go on being so.
    for (std::size_t i = section; i < sections.size(); ++i) {
        const std::optional<StoryId>& own = (*sections[i].props).*field;
        if (i > section && own && own != shown)
            break;
        if (i > section && !own)
            continue;
        SectionProps now = *sections[i].props;
        now.*field = story->id;
        result.steps.push_back(stepFor(document, sections[i], std::move(now)));
    }
    for (AnchorRecord& record : anchors)
        result.steps.emplace_back(SetAnchor{record.anchor.id, std::move(record)});
    return HeaderFooterEdit{story->id, std::move(result)};
}

Result<Transaction> linkHeaderFooter(const EditContext& context, std::size_t section, StoryKind kind,
                                     PagePart part) {
    const Document& document = context.document;
    std::vector<SectionEnd> sections = sectionsOf(document);
    const StoryField field = fieldOf(kind, part);
    if (!field || section >= sections.size())
        return refusal("there is no such header or footer", "link a header or footer");
    const std::optional<StoryId> own = (*sections[section].props).*field;
    if (!own || isLinked(sections, section, field))
        return Transaction{};

    Transaction result{{}, context.selection, UndoLabel::HeaderFooter};
    for (std::size_t i = section; i < sections.size(); ++i) {
        const std::optional<StoryId>& each = (*sections[i].props).*field;
        if (each && each != own)
            break;
        if (!each)
            continue;
        SectionProps now = *sections[i].props;
        now.*field = std::nullopt;
        result.steps.push_back(stepFor(document, sections[i], now));
        sections[i].props = shared(std::move(now));
    }
    const bool isUsed = std::ranges::any_of(sections, [&own](const SectionEnd& each) {
        return names(*each.props, *own) ||
               (each.props->propsChange && names(*each.props->propsChange->old, *own));
    });
    if (isUsed)
        return result;
    const std::optional<BlockPath> caret = findNode(document, context.selection.head.block);
    if (caret && caret->story->id == *own) {
        const std::optional<StoryId> shown = shownIn(sections, section, field);
        const Ref<Story> next = shown ? document.stories->find(*shown) : nullptr;
        result.selectionAfter = caretIn(next ? *next : *document.stories->body());
    }
    result.steps.emplace_back(SetPart{RemoveStory{*own}});
    return result;
}

} // namespace de
