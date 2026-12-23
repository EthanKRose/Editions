#include "core/derived/field_summary.h"

#include "core/derived/field_instruction.h"

#include <algorithm>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>

namespace de {

namespace {

// The format after \*, if it is a number format. The case of its first letter says which letters it means.
bool readFormat(FieldUse& use, const std::u16string& name) {
    const bool isUpper = !name.empty() && name.front() >= u'A' && name.front() <= u'Z';
    const auto is = [&name](std::u16string_view known) { return equalIgnoringCase(name, known); };
    using enum NumberFormat;
    if (is(u"mergeformat") || is(u"charformat"))
        return true; // how it looks, which the runs of the saved result say
    use.isLowerCase = is(u"cardtext") || is(u"ordtext");
    if (is(u"arabic"))
        use.format = Decimal;
    else if (is(u"alphabetic"))
        use.format = isUpper ? UpperLetter : LowerLetter;
    else if (is(u"roman"))
        use.format = isUpper ? UpperRoman : LowerRoman;
    else if (is(u"ordinal"))
        use.format = Ordinal;
    else if (is(u"cardtext"))
        use.format = CardinalText;
    else if (is(u"ordtext"))
        use.format = OrdinalText;
    else
        return false;
    return true;
}

void readSeq(FieldUse& use, const FieldInstruction& instruction) {
    bool hasFormat = false;
    for (const FieldSwitch& each : instruction.switches) {
        switch (each.letter) {
        case u'n':
            break;
        case u'c':
            use.isRepeat = true;
            break;
        case u'h':
            use.isHidden = true;
            break;
        case u'r':
            if (const auto number = parseNumber(each.value.value_or(std::u16string())))
                use.reset = number;
            break;
        case u'*':
            if (each.value) {
                hasFormat = true;
                use.isSupported = readFormat(use, *each.value) && use.isSupported;
            }
            break;
        default:
            use.isSupported = false;
        }
    }
    use.isHidden = use.isHidden && !hasFormat; // as Word does
}

void readRef(FieldUse& use, const FieldInstruction& instruction) {
    using enum FieldUse::Number;
    for (const FieldSwitch& each : instruction.switches) {
        switch (each.letter) {
        case u'h': // a link
            break;
        case u'n':
            use.number = Own;
            break;
        case u'r':
            use.number = Relative;
            break;
        case u'w':
            use.number = Full;
            break;
        case u'*': {
            const std::u16string format = each.value.value_or(std::u16string());
            const bool isLook =
                equalIgnoringCase(format, u"mergeformat") || equalIgnoringCase(format, u"charformat");
            use.isSupported = use.isSupported && (format.empty() || isLook);
            break;
        }
        default:
            use.isSupported = false;
        }
    }
}

std::optional<FieldUse> useOf(const Ref<Field>& field, std::uint32_t offset) {
    const FieldSpec& spec = field->spec;
    if (spec.kind != FieldKind::Seq && spec.kind != FieldKind::Ref)
        return {};
    FieldUse use;
    use.offset = offset;
    use.field = field;
    use.isSeq = spec.kind == FieldKind::Seq;
    const FieldInstruction instruction = parseInstruction(spec.instruction, use.isSeq ? u"rs*#" : u"d*#");
    if (use.isSeq)
        readSeq(use, instruction);
    else
        readRef(use, instruction);
    use.isSupported = use.isSupported && !spec.locked;
    const std::vector<std::u16string>& words = instruction.words;
    use.name = !spec.target.empty() ? spec.target : words.size() > 1 ? words[1] : std::u16string();
    if (use.isSeq) {
        if (use.name.empty() || words.size() > 2) // the number at a bookmark, which does not count
            return {};
        std::ranges::transform(use.name, use.name.begin(), lowerCase);
    }
    return use;
}

class Summarizer {
public:
    explicit Summarizer(FieldSummary& result) : result_(result) {}

    // Recurses with the nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
    void add(const BlockList::Chunk& chunk, bool isDeleted) {
        for (const BlockList::Entry& entry : chunk)
            std::visit([&](const auto& node) { addNode(*node, isDeleted); }, entry.block);
    }

private:
    static bool isGone(const Ref<RevisionMarks>& marks) { return marks && marks->deleted; }

    template <class Node> void addNode(const Node& node, bool isDeleted) {
        if constexpr (requires { node.props; })
            result_.shape.emplace_back(node.id, node.props);
        if constexpr (std::is_same_v<Node, Paragraph>)
            addFields(node, isDeleted);
        if constexpr (std::is_same_v<Node, Table>) {
            const TablePlace outer =
                std::exchange(place_, {node.props, 0, static_cast<std::uint32_t>(node.rows.size()), 0, 1});
            for (const Ref<Row>& row : node.rows) {
                addNode(*row, isDeleted || isGone(row->marks));
                ++place_.row;
            }
            place_ = outer;
        }
        if constexpr (std::is_same_v<Node, Row>) {
            place_.column = 0;
            place_.columns = static_cast<std::uint32_t>(node.cells.size());
            for (const Ref<Cell>& cell : node.cells) {
                addNode(*cell, isDeleted || isGone(cell->marks));
                ++place_.column;
            }
        }
        if constexpr (requires { node.children; })
            for (const Ref<BlockList::Chunk>& chunk : node.children.chunks())
                add(*chunk, isDeleted);
        if constexpr (std::is_same_v<Node, Cell>)
            result_.shape.emplace_back();
    }

    void addFields(const Paragraph& paragraph, bool isDeleted) {
        const std::size_t first = result_.uses.size(), firstObject = result_.objects.size();
        if (!isDeleted) {
            auto run = paragraph.runs.begin();
            std::size_t offset = 0;
            for (const InlineObject& object : paragraph.objects) {
                offset = paragraph.text.find(objectCharacter, offset);
                result_.objects.push_back(static_cast<std::uint32_t>(offset));
                while (run->end <= offset)
                    ++run;
                const auto* field = std::get_if<Ref<Field>>(&object);
                if (field && !isGone(run->marks))
                    if (auto use = useOf(*field, static_cast<std::uint32_t>(offset)))
                        result_.uses.push_back(std::move(*use));
                ++offset;
            }
        }
        result_.paragraphs.push_back(
            {&paragraph, isDeleted, first, result_.uses.size(), firstObject, result_.objects.size(), place_});
    }

    FieldSummary& result_;
    TablePlace place_; // of what is added next
};

} // namespace

std::vector<StorySummary> summarize(const Document& document, const std::vector<StorySummary>& previous) {
    std::unordered_map<const BlockList::Chunk*, std::shared_ptr<const FieldSummary>> known;
    for (const StorySummary& story : previous)
        for (const auto& piece : story.pieces)
            known.emplace(piece->chunk.get(), piece);

    std::vector<StorySummary> result;
    const auto add = [&](const Story& story) {
        StorySummary summary;
        for (const Ref<BlockList::Chunk>& chunk : story.blocks.chunks()) {
            std::shared_ptr<const FieldSummary>& piece = known[chunk.get()];
            if (!piece) {
                FieldSummary made;
                made.chunk = chunk;
                Summarizer(made).add(*chunk, false);
                piece = std::make_shared<const FieldSummary>(std::move(made));
            }
            summary.pieces.push_back(piece);
        }
        result.push_back(std::move(summary));
    };
    const Ref<Story> body = document.stories->body();
    add(*body);
    for (const Ref<Story>& story : document.stories->all())
        if (story != body)
            add(*story);
    return result;
}

} // namespace de
