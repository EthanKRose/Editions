#include "core/derived/list_labels.h"

#include "core/derived/number_text.h"
#include "core/style/list_level.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace de {

namespace {

constexpr std::size_t levels = maxListLevel + 1;

// The counts of one story.
class Counter {
public:
    Counter(const Document& document, StyleResolver& resolver, std::vector<ListLabel>& labels)
        : document_(document), resolver_(resolver), labels_(labels) {}

    // Recurses with the nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
    void walk(const BlockList& blocks, const TablePlace& place) {
        for (const Block& block : blocks)
            std::visit([&](const auto& node) { visit(node, place); }, block);
    }

private:
    template <class Node>
    void visit([[maybe_unused]] const Ref<Node>& node, [[maybe_unused]] const TablePlace& place) {
        if (!node)
            return;
        if constexpr (std::is_same_v<Node, Paragraph>)
            count(*node, place);
        else if constexpr (std::is_same_v<Node, Table>)
            walkTable(*node);
        else if constexpr (requires { node->children; })
            walk(node->children, place);
    }

    void walkTable(const Table& table) {
        TablePlace place{table.props, 0, static_cast<std::uint32_t>(table.rows.size()), 0, 1};
        for (const Ref<Row>& row : table.rows) {
            if (row) {
                place.column = 0;
                place.columns = static_cast<std::uint32_t>(row->cells.size());
                for (const Ref<Cell>& cell : row->cells) {
                    if (cell)
                        walk(cell->children, place);
                    ++place.column;
                }
            }
            ++place.row;
        }
    }

    std::optional<ListLevel> find(NumId list, std::uint32_t level) const {
        if (!document_.numbering)
            return std::nullopt;
        return findListLevel(*document_.numbering,
                             document_.styles ? *document_.styles : *emptyOf<StyleSheet>(), list, level);
    }

    static std::uint32_t startOf(const ListLevel& level) {
        return level.startOverride.value_or(level.level ? level.level->start : 1);
    }

    void count(const Paragraph& paragraph, const TablePlace& place) {
        const Ref<ParagraphProps> props = resolver_.paragraph(document_, paragraph.props, place);
        const NumId list = props->numbering.value_or(NumId{});
        const std::uint32_t at = props->numberingLevel.value_or(0);
        const std::optional<ListLevel> own = find(list, at);
        if (!own)
            return;
        if (!own->level) { // the list does not define this level: nothing to count or show
            labels_.push_back({paragraph.id, list, at, {}, LabelSuffix::Nothing, Alignment::Start});
            return;
        }

        auto& counts = counts_[own->definition];
        for (std::uint32_t above = 0; above < at; ++above) // a skipped level counts as begun
            if (!counts[above]) {
                const std::optional<ListLevel> level = find(list, above);
                counts[above] = level ? startOf(*level) : 1;
            }
        const bool restart = own->startOverride && restarted_.insert({list, at}).second;
        std::optional<std::uint32_t>& count = counts[at];
        const bool begins = restart || !count;
        const std::uint32_t last = count.value_or(0);
        const std::uint32_t largest = std::numeric_limits<std::uint32_t>::max();
        count = begins ? startOf(*own) : last + (last < largest ? 1U : 0U);

        for (std::uint32_t below = at + 1; below < levels; ++below) {
            const std::optional<ListLevel> level = find(list, below);
            // restartAfter is a level number from 1: only a paragraph of that level or above restarts.
            const std::optional<std::uint32_t> after =
                level && level->level ? level->level->restartAfter : std::nullopt;
            if (!after || at < *after)
                counts[below].reset();
        }
        labels_.push_back({paragraph.id, list, at, text(list, at, *own->level, counts), own->level->suffix,
                           own->level->alignment});
    }

    // The level's text with %1 to %9 replaced by the counts of those levels.
    std::u16string text(NumId list, std::uint32_t at, const NumberingLevel& own,
                        const std::array<std::optional<std::uint32_t>, levels>& counts) const {
        std::u16string result;
        if (own.format == NumberFormat::Bullet)
            result = own.text.substr(0, maxLabelLength);
        else {
            // What is read is bounded too: a long text that adds nothing to the label costs no more.
            const std::u16string_view source = std::u16string_view(own.text).substr(0, maxLabelLength);
            for (std::size_t i = 0; i < source.size() && result.size() < maxLabelLength; ++i) {
                const char16_t c = source[i];
                const char16_t next = i + 1 < source.size() ? source[i + 1] : u'\0';
                if (c != u'%' || next < u'1' || next > u'9') {
                    result += c;
                    continue;
                }
                ++i;
                const auto referred = static_cast<std::uint32_t>(next - u'1');
                const std::optional<ListLevel> level = find(list, referred);
                const std::optional<std::uint32_t> count = referred <= at ? counts[referred] : std::nullopt;
                if (!count || !level)
                    continue; // a deeper level has no number here
                NumberFormat format = level->level ? level->level->format : NumberFormat::Decimal;
                if (own.legal && format != NumberFormat::Bullet && format != NumberFormat::None)
                    format = NumberFormat::Decimal;
                result += numberText(*count, format);
            }
        }
        if (result.size() > maxLabelLength)
            result.resize(maxLabelLength);
        if (result.size() == maxLabelLength && result.back() >= 0xD800 && result.back() <= 0xDBFF)
            result.pop_back(); // never half of a surrogate pair
        return result;
    }

    const Document& document_;
    StyleResolver& resolver_;
    std::vector<ListLabel>& labels_;
    std::map<const AbstractNumbering*, std::array<std::optional<std::uint32_t>, levels>> counts_;
    std::set<std::pair<NumId, std::uint32_t>> restarted_; // start overrides already applied
};

} // namespace

std::vector<ListLabel> computeListLabels(const Document& document) {
    std::vector<ListLabel> labels;
    StyleResolver resolver;
    const auto walk = [&](const Ref<Story>& story) {
        if (story)
            Counter(document, resolver, labels).walk(story->blocks, {});
    };
    if (!document.stories)
        return labels;
    const Ref<Story> body = document.stories->body();
    walk(body);
    for (const Ref<Story>& story : document.stories->all())
        if (story != body)
            walk(story);
    return labels;
}

} // namespace de
