#include "core/derived/paragraph_numbers.h"

#include "core/style/list_level.h"
#include "core/style/style_index.h"

#include <algorithm>
#include <string_view>

namespace de {

namespace {

// The levels whose numbers a label of this level has in it, one bit each.
std::uint16_t shownBy(const NumberingLevel* level, std::uint32_t own) {
    std::uint32_t result = 1U << own;
    if (level && level->format != NumberFormat::Bullet) {
        const std::u16string_view text = std::u16string_view(level->text).substr(0, maxLabelLength);
        for (std::size_t i = 0; i + 1 < text.size(); ++i)
            if (text[i] == u'%' && text[i + 1] >= u'1' && text[i + 1] <= u'9')
                result |= 1U << static_cast<std::uint32_t>(text[i + 1] - u'1');
    }
    return static_cast<std::uint16_t>(result);
}

} // namespace

ParagraphNumbers::ParagraphNumbers(const Document& document, const std::vector<StorySummary>& stories,
                                   const std::vector<ListLabel>& labels,
                                   const std::unordered_set<BlockId>& asked)
    : labels_(labels) {
    const StyleIndex styles(*document.styles);
    ListLevels lists(*document.numbering, styles);
    std::size_t next = 0; // labels are in the same order as paragraphs
    for (const StorySummary& story : stories) {
        std::unordered_map<const AbstractNumbering*, Context> open; // each list counts on its own
        for (const auto& piece : story.pieces) {
            for (const FieldSummary::Place& place : piece->paragraphs) {
                const BlockId id = place.paragraph->id;
                if (next == labels.size() || labels[next].paragraph != id)
                    continue;
                const ListLabel& label = labels[next];
                const std::uint32_t own = std::min(label.level, maxListLevel);
                const ListLevel* level = lists.find(label.list, own);
                Context& context =
                    open.try_emplace(level ? level->definition : nullptr, Context{{}, {}, none})
                        .first->second;
                if (context.own == none)
                    context.labels.fill(none);
                context.own = own;
                context.labels.at(own) = next;
                context.shows.at(own) = shownBy(level ? level->level : nullptr, own);
                std::fill(context.labels.begin() + own + 1, context.labels.end(), none);
                if (asked.contains(id))
                    contexts_.emplace(id, context);
                ++next;
            }
        }
    }
}

std::u16string ParagraphNumbers::numberOf(BlockId target, BlockId from, FieldUse::Number kind) const {
    const auto found = contexts_.find(target);
    if (found == contexts_.end())
        return u"0";
    const Context& context = found->second;
    std::u16string result = labels_[context.labels.at(context.own)].text;
    if (kind != FieldUse::Number::Own) {
        const auto origin = contexts_.find(from);
        const bool isRelative = kind == FieldUse::Number::Relative && origin != contexts_.end();
        std::size_t shared = 0; // the levels at which both are under the same paragraph
        while (isRelative && shared < context.own &&
               context.labels.at(shared) == origin->second.labels.at(shared))
            ++shared;
        std::uint32_t shown = context.shows.at(context.own);
        for (std::size_t level = context.own; level-- > shared;) {
            if (context.labels.at(level) == none || (shown & (1U << level)) != 0)
                continue;
            result.insert(0, labels_[context.labels.at(level)].text);
            shown |= context.shows.at(level);
        }
    }
    result.resize(result.find_last_not_of(u'.') + 1); // to 0 if there is none
    return result.empty() ? u"0" : result;
}

} // namespace de
