#include "core/commands/find.h"

#include "core/commands/draft.h"
#include "core/commands/sections.h"
#include "core/commands/table_grid.h"
#include "core/commands/text_search.h"
#include "core/derived/field_values.h"
#include "core/derived/placed_walk.h"
#include "core/derived/visible_text.h"
#include "core/model/walk.h"
#include "core/text/graphemes.h"

#include <algorithm>
#include <array>
#include <memory>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace de {

namespace {

const OpaqueInline* fieldMarker(const InlineObject& object) {
    const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object);
    return opaque && (*opaque)->role != MarkerRole::None ? opaque->get() : nullptr;
}

// Which paragraphs and which text of a story are results of fields: those in contents lists, and what is
// between the markers of a field.
class Results {
public:
    explicit Results(const Story& story) {
        walk(story.blocks, [this](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph)
                for (const InlineObject& object : paragraph->objects)
                    if (const OpaqueInline* marker = fieldMarker(object))
                        ++left_[marker->pair].first;
        });
    }
    void addList(const FieldBlock& list) {
        walk(list.children, [this](BlockId id, const Paragraph* paragraph) {
            if (paragraph)
                inLists_.insert(id);
        });
    }
    bool isInList(BlockId paragraph) const { return inLists_.contains(paragraph); }

    // Goes over the next marker of the story. A field is open from its first marker to its last.
    void pass(const OpaqueInline& marker) {
        auto& [left, isOpen] = left_[marker.pair];
        if (!std::exchange(isOpen, true))
            ++open_;
        if (--left == 0)
            --open_;
    }
    void passAll(const BlockList& blocks) {
        walk(blocks, [this](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph)
                for (const InlineObject& object : paragraph->objects)
                    if (const OpaqueInline* marker = fieldMarker(object))
                        pass(*marker);
        });
    }
    bool isInField() const { return open_ > 0; }

private:
    std::unordered_map<PairId, std::pair<std::size_t, bool>> left_;
    std::unordered_set<BlockId> inLists_;
    std::size_t open_ = 0;
};

// What the paragraph shows. Goes over all of its field markers, also those that are deleted.
SeenText seenText(const Paragraph& paragraph, const TablePlace& place, HiddenRuns& hidden,
                  const FieldValues& values, Results& results) {
    SeenText result;
    const bool isInList = results.isInList(paragraph.id);
    auto object = paragraph.objects.begin();
    std::uint32_t offset = 0;
    for (const Run& run : paragraph.runs) {
        const bool isSeen = !isDeleted(run) && !hidden.isHidden(run.props, paragraph.props, place);
        for (; offset < run.end; ++offset) {
            const char16_t unit = paragraph.text[offset];
            const InlineObject* held = unit == objectCharacter ? &*object++ : nullptr;
            const OpaqueInline* marker = held ? fieldMarker(*held) : nullptr;
            if (marker)
                results.pass(*marker);
            if (!isSeen || marker)
                continue;
            if (const auto* field = held ? std::get_if<Ref<Field>>(held) : nullptr) {
                const FieldValue* value = values.find(paragraph.id, offset);
                result.text += value ? value->text : savedText(**field, paragraph.props, place, hidden);
                result.isFixed.resize(result.text.size(), true);
            } else {
                result.text += unit;
                result.isFixed.push_back(isInList || results.isInField());
            }
            result.offsets.resize(result.text.size(), offset);
        }
    }
    return result;
}

// Finds one query in one text after another, by Knuth, Morris and Pratt.
class Finder {
public:
    explicit Finder(const TextQuery& query)
        : query_(query), wanted_(query.matchCase ? query.text : foldCase(query.text).text) {
        fallback_.resize(wanted_.size() + 1);
        for (std::size_t i = 1, length = 0; i < wanted_.size(); ++i) {
            while (length > 0 && wanted_[i] != wanted_[length])
                length = fallback_[length];
            length += wanted_[i] == wanted_[length] ? 1U : 0U;
            fallback_[i + 1] = length;
        }
    }

    std::vector<SeenMatch> matches(const Paragraph& paragraph, const SeenText& seen) const {
        std::vector<SeenMatch> result;
        const FoldedText folded = query_.matchCase ? FoldedText{} : foldCase(seen.text);
        const std::u16string& text = query_.matchCase ? seen.text : folded.text;
        std::vector<TextBreak> breaks; // looked for when they are first needed
        std::vector<TextBreak> ownBreaks;
        std::size_t length = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            while (length > 0 && text[i] != wanted_[length])
                length = fallback_[length];
            length += text[i] == wanted_[length] ? 1U : 0U;
            if (length < wanted_.size())
                continue;
            length = fallback_[length];
            SeenMatch match{i + 1 - wanted_.size(), i + 1, true};
            if (!query_.matchCase) {
                // Not from or to the middle of a letter that folds to several.
                const std::vector<std::uint32_t>& origins = folded.origins;
                if ((match.from > 0 && origins[match.from] == origins[match.from - 1]) ||
                    origins[match.to] == origins[match.to - 1])
                    continue;
                match = {origins[match.from], origins[match.to], true};
            }
            if (breaks.empty()) {
                breaks = breaksOf(seen.text);
                ownBreaks = breaksOf(paragraph.text);
            }
            const TextBreak least = query_.wholeWords ? TextBreak::Word : TextBreak::Grapheme;
            const TextMatch place = matchIn(paragraph, seen, match);
            if (breaks[match.from] < least || breaks[match.to] < least ||
                ownBreaks[place.from.offset] == TextBreak::None ||
                ownBreaks[place.to.offset] == TextBreak::None)
                continue;
            match.isReplaceable = place.isReplaceable;
            result.push_back(match);
            length = 0; // the next one begins behind it
        }
        return result;
    }

private:
    const TextQuery& query_;
    std::u16string wanted_;
    std::vector<std::size_t> fallback_; // for each length that fits, the next shorter one that does as well
};

// The stories that are searched, in order.
std::vector<Ref<Story>> storiesOf(const Document& document) {
    std::vector<Ref<Story>> result{document.stories->body()};
    std::unordered_set<StoryId> known;
    const auto add = [&](const std::optional<StoryId>& id) {
        const Ref<Story> story = id && known.insert(*id).second ? document.stories->find(*id) : nullptr;
        if (story)
            result.push_back(story);
    };
    walk(document.stories->body()->blocks, [&add](BlockId /*id*/, const Paragraph* paragraph) {
        if (!paragraph || paragraph->objects.empty())
            return;
        auto object = paragraph->objects.begin();
        for (std::uint32_t i = 0; i < paragraph->text.size(); ++i) {
            const auto* note =
                paragraph->text[i] == objectCharacter ? std::get_if<Ref<NoteRef>>(&*object++) : nullptr;
            if (note && !isDeleted(runAt(*paragraph, i))) // its note goes with it
                add((*note)->story);
        }
    });
    // First, default and even, of the header and of the footer, as the sections up to here have named them.
    std::array<std::optional<StoryId>, 6> shown;
    for (const SectionEnd& section : sectionsOf(document)) {
        const SectionProps& props = *section.props;
        const std::array named{&props.headerFirst, &props.headerDefault, &props.headerEven,
                               &props.footerFirst, &props.footerDefault, &props.footerEven};
        const std::array isUsed{props.differentFirstPage.value_or(false), true,
                                document.settings->evenAndOddHeaders};
        for (std::size_t i = 0; i < named.size(); ++i) {
            if (*named.at(i))
                shown.at(i) = *named.at(i);
            if (isUsed.at(i % isUsed.size()))
                add(shown.at(i));
        }
    }
    return result;
}

} // namespace

TextMatch matchIn(const Paragraph& paragraph, const SeenText& seen, const SeenMatch& match) {
    const auto begin = seen.isFixed.begin();
    const bool isFixed = std::find(begin + static_cast<std::ptrdiff_t>(match.from),
                                   begin + static_cast<std::ptrdiff_t>(match.to),
                                   true) != begin + static_cast<std::ptrdiff_t>(match.to);
    return {
        {paragraph.id, seen.offsets[match.from]}, {paragraph.id, seen.offsets[match.to - 1] + 1}, !isFixed};
}

bool eachMatch(const Document& document, const TextQuery& query, const VisitMatches& visit,
               const std::function<bool()>& goesOn) {
    if (query.text.empty() || query.text.find(objectCharacter) != std::u16string::npos)
        return true;
    bool isStopped = false;
    const Finder finder(query);
    HiddenRuns hidden(document);
    const FieldValues values = computeFieldValues(document);
    for (const Ref<Story>& story : storiesOf(document)) {
        Results results(*story);
        walkPlaced(
            story->blocks, {},
            [&](const Paragraph& paragraph, const TablePlace& place) {
                isStopped = isStopped || (goesOn && !goesOn());
                if (isStopped)
                    return;
                const SeenText seen = seenText(paragraph, place, hidden, values, results);
                if (const std::vector<SeenMatch> matches = finder.matches(paragraph, seen); !matches.empty())
                    visit(*story, paragraph, seen, matches);
            },
            [&results, &isStopped](const auto& node) {
                if (isStopped)
                    return false;
                using Node = std::decay_t<decltype(node)>;
                if constexpr (std::is_same_v<Node, FieldBlock>) {
                    results.addList(node);
                } else if constexpr (std::is_same_v<Node, Cell>) {
                    if (continues(node)) { // the merge hides what is in it
                        results.passAll(node.children);
                        return false;
                    }
                }
                return true;
            });
        if (isStopped)
            return false;
    }
    return true;
}

std::vector<TextMatch> findAll(const Document& document, const TextQuery& query) {
    return findAll(document, query, {}).value_or(std::vector<TextMatch>{});
}

std::optional<std::vector<TextMatch>> findAll(const Document& document, const TextQuery& query,
                                              const std::function<bool()>& goesOn) {
    std::vector<TextMatch> result;
    const bool isDone = eachMatch(
        document, query,
        [&result](const Story& /*story*/, const Paragraph& paragraph, const SeenText& seen,
                  const std::vector<SeenMatch>& matches) {
            for (const SeenMatch& match : matches)
                result.push_back(matchIn(paragraph, seen, match));
        },
        goesOn);
    return isDone ? std::optional(std::move(result)) : std::nullopt;
}

std::optional<TextMatch> findText(const Document& document, const TextQuery& query, Position from,
                                  FindDirection direction) {
    return findText(document, findAll(document, query), from, direction);
}

std::optional<TextMatch> findText(const Document& document, const std::vector<TextMatch>& all, Position from,
                                  FindDirection direction) {
    if (all.empty())
        return {};
    // The paragraphs by their place in the order, as far as the one that is asked for.
    std::unordered_set<BlockId> before;
    bool isFound = false;
    for (const Ref<Story>& story : storiesOf(document)) {
        walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
            isFound = isFound || id == from.block;
            if (paragraph && !isFound)
                before.insert(id);
        });
        if (isFound)
            break;
    }
    if (!isFound)
        before.clear();
    const bool isForward = direction == FindDirection::Forward;
    // Whether it is on the near side of the place: too early to be next, or early enough to be the one
    // before.
    const auto isBefore = [&](const TextMatch& match) {
        if (match.from.block != from.block)
            return before.contains(match.from.block);
        return isForward ? match.from.offset < from.offset : match.to.offset <= from.offset;
    };
    const auto next = std::ranges::partition_point(all, isBefore);
    if (isForward)
        return next == all.end() ? all.front() : *next;
    return next == all.begin() ? all.back() : *std::prev(next);
}

} // namespace de
