#include "core/commands/bookmark_names.h"

#include "core/derived/field_instruction.h"
#include "core/derived/number_text.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <utility>
#include <variant>

namespace de {

namespace {

// Collects each word that starts with `_` wherever a name can be: the words of an instruction and of XML that
// Editions does not understand too. What is no name does no harm. Recurses with the nesting of blocks and
// fields, which importers and commands cap (SPEC 5.5, 8.6).
class UsedNames {
public:
    explicit UsedNames(std::unordered_set<std::u16string>& names) : names_(names) {}

    void add(const Document& document) {
        for (std::size_t i = 0; i < document.anchors->size(); ++i)
            if (const Ref<AnchorPayload>& payload = document.anchors->payload(i)) // a slice may have none
                addWords(payload->name);
        for (const Ref<Story>& story : document.stories->all())
            add(story->blocks);
    }

private:
    void add(const BlockList& blocks) {
        for (const Block& block : blocks)
            std::visit([this](const auto& node) { add(*node); }, block);
    }
    void add(const Paragraph& paragraph) { addContent(paragraph.runs, paragraph.objects); }
    void add(const Table& table) {
        for (const Ref<Row>& row : table.rows)
            for (const Ref<Cell>& cell : row->cells)
                add(cell->children);
    }
    void add(const Wrapper& wrapper) { add(wrapper.children); }
    void add(const FieldBlock& block) {
        add(*block.field);
        add(block.children);
    }
    void add(const OpaqueBlock& block) { addWords(block.xml->xml); }

    void addContent(const std::vector<Run>& runs, const std::vector<InlineObject>& objects) {
        for (const Run& run : runs)
            if (run.link)
                addWords(run.link->anchor);
        for (const InlineObject& object : objects)
            std::visit([this](const auto& held) { add(*held); }, object);
    }
    void add(const Field& field) {
        add(field.spec);
        addContent(field.cached.runs, field.cached.objects);
    }
    void add(const OpaqueInline& object) { addWords(object.xml->xml); }
    void add(const Image& /*image*/) {}
    void add(const NoteRef& /*note*/) {}
    void add(const Break& /*each*/) {}
    void add(const FieldSpec& spec) {
        addWords(spec.target);
        addWords(spec.instruction);
    }

    // Only words of ASCII letters, digits and `_`: new names are such words.
    template <class Text> void addWords(const Text& text) {
        const auto isInWord = [](auto unit) {
            return (unit >= 'a' && unit <= 'z') || (unit >= 'A' && unit <= 'Z') ||
                   (unit >= '0' && unit <= '9') || unit == '_';
        };
        for (auto at = text.begin(); at != text.end();) {
            const auto end = std::find_if_not(at, text.end(), isInWord);
            if (at == end) {
                ++at;
                continue;
            }
            if (*at == '_') {
                std::u16string name;
                for (; at != end; ++at)
                    name += lowerCase(static_cast<char16_t>(*at));
                names_.insert(std::move(name));
            }
            at = end;
        }
    }

    std::unordered_set<std::u16string>& names_;
};

} // namespace

std::u16string BookmarkNames::next(std::u16string_view prefix) {
    constexpr std::size_t digits = 9; // as many as Word writes
    constexpr std::int64_t numbers = 1'000'000'000;
    for (const Document* document : std::exchange(unread_, {}))
        UsedNames(used_).add(*document);
    if (last_ == 0) {
        // In milliseconds, so that long lists that are made one after the other have their own numbers.
        const std::int64_t time =
            std::chrono::floor<std::chrono::milliseconds>(clock_().time_since_epoch()).count();
        last_ = static_cast<std::uint32_t>(std::max<std::int64_t>(time, 0) % numbers);
    }
    std::u16string name;
    do {
        const std::u16string number = numberText(++last_, NumberFormat::Decimal);
        name = prefix;
        name.append(digits - std::min(digits, number.size()), u'0');
        name += number;
    } while (!used_.insert(foldedName(name)).second);
    return name;
}

} // namespace de
