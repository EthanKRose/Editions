#include "core/commands/draft.h"
#include "core/commands/fields.h"
#include "core/derived/field_instruction.h"
#include "core/derived/field_values.h"
#include "core/derived/number_text.h"
#include "core/derived/outline.h"
#include "core/derived/placed_walk.h"
#include "core/derived/visible_text.h"
#include "core/edit/block_path.h"
#include "core/style/default_document.h"
#include "core/style/resolver.h"
#include "core/style/style_index.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

constexpr std::uint32_t levelCount = 9; // levels are 1 to 9 here, as in instructions and names of styles

std::u16string folded(std::u16string_view name) {
    std::u16string result(name);
    std::ranges::transform(result, result.begin(), lowerCase);
    return result;
}

std::u16string withNumber(std::u16string_view name, std::uint32_t number, std::size_t digits = 1) {
    const std::u16string text = numberText(number, NumberFormat::Decimal);
    std::u16string result(name);
    result.append(digits - std::min(digits, text.size()), u'0');
    return result + text;
}

std::u16string_view trimmed(std::u16string_view text) {
    const std::size_t begin = text.find_first_not_of(u' ');
    return begin == std::u16string_view::npos ? std::u16string_view()
                                              : text.substr(begin, text.find_last_not_of(u' ') + 1 - begin);
}

// What the instruction asks for.
class Selector {
public:
    Selector(const FieldInstruction& instruction, const StyleSheet& sheet) {
        const FieldSwitch* own = instruction.find(u'o');
        const FieldSwitch* others = instruction.find(u't');
        const bool isAll = !own && !others && !instruction.find(u'u');
        const LevelRange levels = parseLevels(own && own->value ? *own->value : std::u16string());
        if (isAll || instruction.find(u'u'))
            byOutline_ = levels;

        std::unordered_map<std::u16string, std::uint32_t> byName;
        if (others && others->value)
            readStyles(*others->value, byName);
        if (own || isAll)
            for (std::uint32_t level = levels.first; level <= levels.last; ++level)
                byName.try_emplace(withNumber(u"heading ", level), level);
        for (const Ref<Style>& style : sheet.styles)
            if (style->kind == StyleKind::Paragraph)
                if (const auto found = byName.find(folded(style->name)); found != byName.end())
                    byStyle_.try_emplace(style->id, found->second);

        isLinked_ = instruction.find(u'h') != nullptr;
        if (const FieldSwitch* without = instruction.find(u'n'))
            withoutPage_ = parseLevels(without->value.value_or(std::u16string()));
    }

    // Of a paragraph with these effective properties; nothing if it is no heading for this list.
    std::optional<std::uint32_t> levelOf(const ParagraphProps& props) const {
        if (props.style)
            if (const auto found = byStyle_.find(*props.style); found != byStyle_.end())
                return found->second;
        const std::uint32_t level = props.outlineLevel.value_or(levelCount) + 1;
        return byOutline_ && level <= levelCount && byOutline_->contains(level) ? std::optional(level)
                                                                                : std::nullopt;
    }
    bool isLinked() const { return isLinked_; }
    bool hasPage(std::uint32_t level) const { return !withoutPage_ || !withoutPage_->contains(level); }

private:
    // Names and levels in turn. A name that ends the list without one has level 1.
    static void readStyles(std::u16string_view text,
                           std::unordered_map<std::u16string, std::uint32_t>& result) {
        const char16_t separator = text.find(u';') != std::u16string_view::npos ? u';' : u',';
        const auto next = [&text, separator] {
            const std::size_t end = std::min(text.find(separator), text.size());
            const std::u16string_view part = trimmed(text.substr(0, end));
            text.remove_prefix(std::min(end + 1, text.size()));
            return part;
        };
        while (!text.empty()) {
            const std::u16string_view name = next();
            const std::optional<std::uint32_t> level = text.empty() ? 1 : parseNumber(next());
            if (level && *level >= 1 && *level <= levelCount)
                result.try_emplace(folded(name), *level);
        }
    }

    std::unordered_map<StyleId, std::uint32_t> byStyle_;
    std::optional<LevelRange> byOutline_, withoutPage_;
    bool isLinked_ = false;
};

struct Heading {
    BlockId block;
    std::uint32_t length = 0; // of the paragraph
    std::uint32_t level = 1;
    std::u16string text = {};
};

std::vector<Heading> headingsOf(const Document& document, const Selector& selector) {
    std::vector<Heading> result;
    const FieldValues values = computeFieldValues(document);
    StyleResolver resolver;
    walkPlaced(
        document.stories->body()->blocks, {},
        [&](const Paragraph& paragraph, const TablePlace& place) {
            if (paragraph.text.empty())
                return;
            const auto level = selector.levelOf(*resolver.paragraph(document, paragraph.props, place));
            if (!level)
                return;
            if (std::u16string text = headingText(paragraph, values); !text.empty())
                result.push_back({paragraph.id, static_cast<std::uint32_t>(paragraph.text.size()), *level,
                                  std::move(text)});
        },
        [](const auto& node) { return hasHeadings(node); });
    return result;
}

// Finds the hidden bookmarks of headings, and makes those that are missing.
class Bookmarks {
public:
    explicit Bookmarks(const AnchorTable& anchors) {
        for (std::size_t i = 0; i < anchors.size(); ++i) {
            const Anchor& anchor = anchors.anchors()[i];
            const std::u16string& name = anchors.payload(i)->name;
            if (anchor.kind != AnchorKind::Bookmark || !name.starts_with(u'_'))
                continue;
            used_.insert(folded(name));
            if (name.starts_with(prefix) && anchor.start.block == anchor.end.block &&
                anchor.start != anchor.end)
                byBlock_.try_emplace(anchor.start.block, name);
        }
    }

    // The name of the one in this heading.
    std::u16string in(Draft& draft, const Heading& heading, IdSource& ids) {
        if (const auto found = byBlock_.find(heading.block); found != byBlock_.end())
            return found->second;
        std::u16string name;
        do // as many digits as Word writes
            name = withNumber(prefix, ++last_, 9);
        while (used_.contains(folded(name)));
        AnchorPayload payload;
        payload.name = name;
        const AnchorId id = ids.next<AnchorId>();
        draft.add(SetAnchor{
            id, AnchorRecord{{id, AnchorKind::Bookmark, {heading.block, 0}, {heading.block, heading.length}},
                             std::make_shared<const AnchorPayload>(std::move(payload))}});
        return name;
    }

private:
    static constexpr std::u16string_view prefix = u"_Toc";

    std::unordered_map<BlockId, std::u16string> byBlock_;
    std::unordered_set<std::u16string> used_;
    std::uint32_t last_ = 0;
};

// The IDs of the entry styles for the levels that occur. Makes those that are missing.
std::array<StyleId, levelCount + 1> entryStyles(Draft& draft, const std::vector<Heading>& headings,
                                                Emu textWidth) {
    std::array<bool, levelCount + 1> isNeeded{};
    for (const Heading& heading : headings)
        isNeeded.at(heading.level) = true;
    std::array<StyleId, levelCount + 1> result;
    StyleSheet sheet = *draft.document().styles;
    std::unordered_set<StyleId> used;
    for (const Ref<Style>& style : sheet.styles) {
        used.insert(style->id);
        if (style->kind == StyleKind::Paragraph)
            for (std::uint32_t level = 1; level <= levelCount; ++level)
                if (result.at(level).empty() && equalIgnoringCase(style->name, withNumber(u"toc ", level)))
                    result.at(level) = style->id;
    }
    const Style* normal = StyleIndex(*draft.document().styles).fallback(StyleKind::Paragraph);
    bool isAnyMissing = false;
    for (std::uint32_t level = 1; level <= levelCount; ++level) {
        if (!isNeeded.at(level) || !result.at(level).empty())
            continue;
        isAnyMissing = true;
        Style style = contentsStyle(level, textWidth);
        while (used.contains(style.id)) // by a style with another name
            style.id += 'a';
        style.basedOn = style.next = normal ? std::optional(normal->id) : std::nullopt;
        used.insert(style.id);
        result.at(level) = style.id;
        sheet.styles.push_back(std::make_shared<const Style>(std::move(style)));
    }
    if (isAnyMissing)
        draft.add(SetPart{std::make_shared<const StyleSheet>(std::move(sheet))});
    return result;
}

// What the page numbers in the old list show, by bookmark.
std::unordered_map<std::u16string, std::u16string> pageNumbers(const FieldBlock& contents) {
    std::unordered_map<std::u16string, std::u16string> result;
    walk(contents.children, [&result](BlockId /*id*/, const Paragraph* paragraph) {
        if (!paragraph)
            return;
        for (const InlineObject& object : paragraph->objects)
            if (const auto* field = std::get_if<Ref<Field>>(&object);
                field && (*field)->spec.kind == FieldKind::PageRef)
                result.try_emplace((*field)->spec.target, savedText(**field));
    });
    return result;
}

Run plainRun(std::size_t end, const Ref<Link>& link = nullptr) {
    Run result;
    result.end = static_cast<std::uint32_t>(end);
    result.link = link;
    return result;
}

Ref<Field> pageField(const std::u16string& bookmark, bool isLinked, std::u16string saved) {
    Field result;
    result.spec.kind = FieldKind::PageRef;
    result.spec.instruction = u" PAGEREF " + bookmark + (isLinked ? u" \\h " : u" ");
    result.spec.target = bookmark;
    result.cached.text = std::move(saved);
    if (!result.cached.text.empty() && result.cached.text.find(objectCharacter) == std::u16string::npos)
        result.cached.runs = {plainRun(result.cached.text.size())};
    return std::make_shared<const Field>(std::move(result));
}

std::vector<Paragraph> entriesFor(Draft& draft, const std::vector<Heading>& headings,
                                  const Selector& selector, const FieldBlock& old, Emu textWidth,
                                  IdSource& ids) {
    if (headings.empty()) {
        Paragraph message;
        message.text = u"There are no headings to list yet.";
        message.runs = {plainRun(message.text.size())};
        return {std::move(message)};
    }
    const auto styles = entryStyles(draft, headings, textWidth);
    std::array<Ref<ParagraphProps>, levelCount + 1> looks; // shared by all entries of a level
    for (std::size_t level = 1; level <= levelCount; ++level) {
        ParagraphProps props;
        props.style = styles.at(level);
        looks.at(level) = std::make_shared<const ParagraphProps>(std::move(props));
    }
    const auto pages = pageNumbers(old);
    Bookmarks bookmarks(*draft.document().anchors);
    std::vector<Paragraph> result;
    result.reserve(headings.size());
    for (const Heading& heading : headings) {
        Paragraph entry;
        entry.props = looks.at(heading.level);
        entry.text = heading.text;
        const bool hasPage = selector.hasPage(heading.level);
        const std::u16string bookmark =
            hasPage || selector.isLinked() ? bookmarks.in(draft, heading, ids) : std::u16string();
        if (hasPage) {
            const auto page = pages.find(bookmark);
            entry.text += {u'\t', objectCharacter};
            entry.objects = {pageField(bookmark, selector.isLinked(),
                                       page == pages.end() ? std::u16string() : page->second)};
        }
        Ref<Link> link;
        if (selector.isLinked())
            link = std::make_shared<const Link>(Link{{}, bookmark, {}, {}});
        entry.runs = {plainRun(entry.text.size(), link)};
        result.push_back(std::move(entry));
    }
    return result;
}

// Gives the entries IDs and returns true, or returns false if they are what the list has already.
bool isNew(std::vector<Paragraph>& entries, const BlockList& old, IdSource& ids) {
    if (entries.size() == old.size() &&
        std::ranges::equal(entries, old, [](Paragraph& entry, const Block& block) {
            const auto* paragraph = std::get_if<Ref<Paragraph>>(&block);
            entry.id = paragraph ? (*paragraph)->id : BlockId{};
            return paragraph && entry == **paragraph;
        }))
        return false;
    for (Paragraph& entry : entries)
        entry.id = ids.next<BlockId>();
    return true;
}

} // namespace

Result<Transaction> updateContents(const EditContext& context, BlockId contents) {
    const BlockPath path = findNode(context.document, contents).value_or(BlockPath());
    const auto* held =
        !path.levels.empty() ? std::get_if<Ref<FieldBlock>>(&path.levels.front().node) : nullptr;
    if (!held || (*held)->field->kind != FieldKind::Toc)
        return Error{ErrorCode::InvalidArgument, "there is no such contents list", {}};
    const FieldBlock& old = **held;
    if (old.field->locked)
        return Error{ErrorCode::InvalidArgument, "the contents list is locked", {}};
    const FieldInstruction instruction = parseInstruction(old.field->instruction, u"abcdflnopst");
    for (const char16_t letter : {u'a', u'b', u'c', u'f', u'l'})
        if (instruction.find(letter))
            return Error{
                ErrorCode::InvalidArgument, "lists of anything but headings cannot be updated yet", {}};

    const Selector selector(instruction, *context.document.styles);
    const std::vector<Heading> headings = headingsOf(context.document, selector);
    Draft draft(context.document, context.selection.head);
    std::vector<Paragraph> entries = entriesFor(
        draft, headings, selector, old, availableWidth(context.document, path, contents), context.ids);
    walk(old.children, [&entries](BlockId /*id*/, const Paragraph* paragraph) {
        if (paragraph && paragraph->mark.sectionBreak) // only the last one can have it
            entries.back().mark.sectionBreak = paragraph->mark.sectionBreak;
    });
    if (isNew(entries, old.children, context.ids)) {
        const Position start{entries.front().id, 0};
        std::vector<Block> blocks;
        blocks.reserve(entries.size());
        for (Paragraph& entry : entries)
            blocks.emplace_back(std::make_shared<const Paragraph>(std::move(entry)));
        draft.add(ReplaceChildren{contents, 0, old.children.size(), std::move(blocks), start});
        draft.moveCaret(start);
        deleteLoneMarkers(draft, context.document); // of a field that reaches out of the list
    }
    // The selection moves with the text; what was in the list goes to its start.
    Transaction result = draft.finish(UndoLabel::UpdateContents);
    result.selectionAfter.reset();
    return result;
}

} // namespace de
