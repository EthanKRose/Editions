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

bool isHidden(std::u16string_view name) { return name.starts_with(u'_'); }

// `_Toc`, or what else tells the purpose of the bookmark: in Word, always three letters.
std::u16string_view prefixOf(std::u16string_view name) {
    const std::u16string_view start = name.substr(0, 4);
    const bool isPlain = start.size() == 4 && std::ranges::all_of(start.substr(1), [](char16_t unit) {
                             return lowerCase(unit) >= u'a' && lowerCase(unit) <= u'z';
                         });
    return isPlain ? start : u"_Ref";
}

// Whether this is a name as Word generates them, such as `_Toc123456789` or `_Ref5`.
bool isGenerated(std::u16string_view name) {
    return name.starts_with(prefixOf(name)) &&
           parseNumber(name.substr(std::min<std::size_t>(name.size(), 4)));
}

} // namespace

void BookmarkNames::read() {
    for (const Document* document : std::exchange(unread_, {}))
        UsedNames(used_).add(*document);
}

bool BookmarkNames::isUsed(std::u16string_view name) {
    read();
    return used_.contains(foldedName(name));
}

std::u16string BookmarkNames::next(std::u16string_view prefix) {
    constexpr std::size_t digits = 9; // as many as Word writes
    constexpr std::int64_t numbers = 1'000'000'000;
    read();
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

PastedBookmarks::PastedBookmarks(const Document& slice, const Document& target, BookmarkNames& names)
    : names_(names), isSame_(slice.id == target.id) {
    const AnchorTable& anchors = *slice.anchors;
    for (std::size_t i = 0; anchors.size() > 0 && i < target.anchors->size(); ++i)
        if (target.anchors->anchors()[i].kind == AnchorKind::Bookmark)
            taken_.insert(foldedName(target.anchors->payload(i)->name));
    // What refers to a name in another document means a bookmark that this one does not have.
    for (std::size_t i = 0; !isSame_ && i < anchors.size(); ++i)
        if (const Ref<AnchorPayload>& payload = anchors.payload(i);
            payload && isHidden(payload->name) && names.isUsed(payload->name))
            taken_.insert(foldedName(payload->name));
    names.avoid(slice);
    for (std::size_t i = 0; i < anchors.size(); ++i) {
        const Anchor& anchor = anchors.anchors()[i];
        const Ref<AnchorPayload>& payload = anchors.payload(i);
        if (!payload || anchor.kind != AnchorKind::Bookmark || !isHidden(payload->name))
            continue;
        const std::u16string folded = foldedName(payload->name);
        brought_.insert(folded);
        const bool isFree = taken_.insert(folded).second;
        const std::u16string name = isFree ? payload->name : names.next(prefixOf(payload->name));
        hidden_.emplace(anchor.id, name);
        // If two in a damaged file share a name, what refers to it means the first.
        referred_.try_emplace(folded, isFree ? std::nullopt : std::optional(name));
    }
}

std::optional<std::u16string> PastedBookmarks::nameOf(const AnchorRecord& bookmark) {
    const std::u16string& name = bookmark.payload->name;
    if (isHidden(name))
        return hidden_.at(bookmark.anchor.id);
    return taken_.insert(foldedName(name)).second ? std::optional(name) : std::nullopt;
}

std::optional<std::u16string> PastedBookmarks::renamed(std::u16string_view name) {
    if (!isHidden(name))
        return {};
    std::u16string folded = foldedName(name);
    const auto found = referred_.find(folded);
    if (found != referred_.end())
        return found->second;
    // Word needs no bookmark for `_top`, the start of the document.
    if (isSame_ || folded == u"_top")
        return {};
    return referred_.emplace(std::move(folded), names_.next(prefixOf(name))).first->second;
}

void PastedBookmarks::renameIn(FieldSpec& spec) {
    if (spec.kind == FieldKind::Seq) // that has the name of a sequence
        return;
    // The part of the document that a contents list covers.
    const FieldInstruction parsed = parseInstruction(spec.instruction, u"b");
    const FieldSwitch* range = spec.kind == FieldKind::Toc ? parsed.find(u'b') : nullptr;
    const bool isNote = parsed.words.size() > 1 && equalIgnoringCase(parsed.words[0], u"NOTEREF");
    // A word may also be something else, such as the frame `_blank`.
    const auto isName = [&](std::u16string_view word) {
        return brought_.contains(foldedName(word)) || equalIgnoringCase(word, spec.target) ||
               (isNote && equalIgnoringCase(word, parsed.words[1])) ||
               (range && range->value && equalIgnoringCase(word, *range->value)) || isGenerated(word);
    };
    std::u16string instruction =
        withWords(spec.instruction, [&](std::u16string_view word) -> std::optional<std::u16string> {
            return isName(word) ? renamed(word) : std::nullopt;
        });
    spec.instruction = std::move(instruction);
    spec.target = renamed(spec.target).value_or(spec.target);
}

} // namespace de
