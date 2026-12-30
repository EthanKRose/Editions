#include "layout/page_numbers.h"

#include "core/derived/field_instruction.h"
#include "core/derived/number_text.h"

#include <algorithm>
#include <cstddef>
#include <functional>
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

// What the instruction of such a field asks for.
struct PageField {
    bool isSupported = true;            // else it shows its saved result
    std::optional<NumberFormat> format; // else that of the section
    bool isLowerCase = false;
    std::u16string target; // of a PageRef, the name of a bookmark

    FieldValue valueOf(std::uint32_t number, std::optional<NumberFormat> usual) const {
        std::u16string text = numberText(number, format.value_or(usual.value_or(NumberFormat::Decimal)));
        if (isLowerCase)
            std::ranges::transform(text, text.begin(), lowerCase);
        return {std::move(text), false};
    }
};

// As for a Seq in core: the case of the first letter says which letters it means.
void readFormat(PageField& use, std::u16string_view name) {
    const bool isUpper = !name.empty() && name.front() >= u'A' && name.front() <= u'Z';
    const auto is = [name](std::u16string_view known) { return equalIgnoringCase(name, known); };
    using enum NumberFormat;
    if (is(u"mergeformat") || is(u"charformat"))
        return; // how it looks, which the runs of the saved result say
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
        use.isSupported = false;
}

PageField read(const Field& field) {
    PageField result;
    const FieldInstruction instruction = parseInstruction(field.spec.instruction, u"*#");
    for (const FieldSwitch& each : instruction.switches) {
        if (each.letter == u'*' && each.value)
            readFormat(result, *each.value);
        else if (each.letter != u'*' && !(each.letter == u'h' && field.spec.kind == FieldKind::PageRef))
            result.isSupported = false;
    }
    result.isSupported = result.isSupported && !field.spec.locked;
    if (field.spec.kind == FieldKind::PageRef)
        result.target = !field.spec.target.empty()     ? field.spec.target
                        : instruction.words.size() > 1 ? instruction.words[1]
                                                       : std::u16string();
    return result;
}

// Calls `visit(leaf, offset, field)` for those of these leaves, in their order. As in core, a deleted one has
// no value.
template <class Visit> void eachPageField(const Leaves& leaves, const Visit& visit) {
    for (const Leaf& leaf : leaves.all) {
        if (!leaf.hasFields)
            continue;
        const Paragraph& paragraph = **leaf.paragraph;
        auto object = paragraph.objects.begin();
        for (std::size_t at = paragraph.text.find(u'\uFFFC'); at != std::u16string::npos;
             at = paragraph.text.find(u'\uFFFC', at + 1), ++object) {
            const auto* field = std::get_if<Ref<Field>>(&*object);
            const FieldKind kind = field ? (*field)->spec.kind : FieldKind::Unknown;
            if (kind != FieldKind::Page && kind != FieldKind::NumPages && kind != FieldKind::PageRef)
                continue;
            const auto run = std::ranges::upper_bound(paragraph.runs, at, {}, &Run::end);
            if (!run->marks || !run->marks->deleted)
                visit(leaf, static_cast<std::uint32_t>(at), **field);
        }
    }
}

// The same for all that have a place in DerivedData::pageValues: those of the body and of notes, and those of
// headers and footers but for Page.
template <class Visit> void eachPageField(const Document& document, const Leaves& body, const Visit& visit) {
    eachPageField(body, visit);
    for (const Ref<Story>& story : document.stories->all())
        if (story->kind == StoryKind::Header || story->kind == StoryKind::Footer)
            eachPageField(Leaves(*story, document.finalSection),
                          [&visit](const Leaf& leaf, std::uint32_t offset, const Field& field) {
                              if (field.spec.kind != FieldKind::Page)
                                  visit(leaf, offset, field);
                          });
        else if (story->kind == StoryKind::Footnote)
            eachPageField(Leaves(*story, document.finalSection), visit);
}

// The page that a place in the body is on.
std::size_t pageOf(const LayoutState& state, std::size_t leaf, std::uint32_t offset, FlowCache& cache) {
    const std::vector<LayoutState::Reach>& reach = state.reach;
    const std::size_t unit = state.leaves->unitOf(leaf), last = state.pages.size() - 1;
    auto page = static_cast<std::size_t>(std::ranges::lower_bound(reach, unit, {}, &LayoutState::Reach::end) -
                                         reach.begin());
    const std::size_t lastUnit = state.leaves->mergedUnitsOf(leaf).second;
    if (page >= last || reach[page].end > lastUnit)
        return std::min(page, last);
    // The next page begins in it, or right before it.
    const Leaf& found = state.leaves->all[leaf];
    const std::uint32_t display = cache.content(state.document, state.derived, found)->map.toDisplay(offset);
    if (!found.place.table) {
        const auto behind = std::ranges::upper_bound(reach, unit, {}, &LayoutState::Reach::end);
        const auto first = state.pages.begin() + static_cast<std::ptrdiff_t>(page);
        const auto there = std::partition_point(
            first, state.pages.begin() + (behind - reach.begin()),
            [display](const Ref<PageLayout>& each) { return each->end.offset <= display; });
        return std::min(static_cast<std::size_t>(there - state.pages.begin()), last);
    }
    // In a row each cell goes on for itself. Hidden text is where the row begins.
    const LeafRow& row = *state.leaves->rowOf(leaf);
    const LeafTable& table = state.leaves->tables[row.table];
    const auto index = static_cast<std::size_t>(&row - state.leaves->rows.data()) - table.firstRow;
    const auto isOfRow = [&, id = (*table.table)->id](const CellBox& box) {
        return box.table == id && box.region == RegionKind::Body && !box.isRepeated && box.row <= index &&
               index < std::size_t{box.row} + box.rows;
    };
    std::size_t result = page;
    while (page < last && reach[page].end == unit && std::ranges::none_of(state.pages[page]->cells, isOfRow))
        result = ++page;
    for (; page <= last; ++page) {
        for (const PlacedFragment& item : state.pages[page]->items) {
            if (item.fragment->block != found.id() || item.isRepeated)
                continue;
            if (item.fragment->lines.front().line->begin <= display)
                result = page;
        }
        if (reach[page].end > lastUnit)
            break;
    }
    return result;
}

// Where the text of notes is on the pages.
class NotePages {
public:
    explicit NotePages(const LayoutState& state) {
        for (std::size_t page = 0; page < state.pages.size(); ++page)
            for (const PlacedNote& note : state.pages[page]->notes)
                for (std::uint32_t i = 0; i < note.items; ++i) {
                    const Ref<Fragment>& part = state.pages[page]->items[note.firstItem + i].fragment;
                    if (part->content)
                        parts_[part->block].emplace_back(page, part);
                }
    }
    // The first one, for a note that is on two. None for a note that nothing refers to.
    std::optional<std::size_t> pageOf(BlockId block, std::uint32_t offset) const {
        const auto found = parts_.find(block);
        if (found == parts_.end())
            return {};
        for (const auto& [page, part] : found->second)
            if (part->content->map.toDisplay(offset) < part->lines.back().line->end)
                return page;
        return found->second.back().first;
    }

private:
    std::unordered_map<BlockId, std::vector<std::pair<std::size_t, Ref<Fragment>>>> parts_;
};

// Where bookmarks begin, by the exact name or else without regard to case. The first one wins, as in core.
class Bookmarks {
public:
    explicit Bookmarks(const Document& document) {
        const AnchorTable& anchors = *document.anchors;
        for (std::size_t i = 0; i < anchors.size(); ++i)
            if (anchors.anchors()[i].kind == AnchorKind::Bookmark) {
                const std::u16string& name = anchors.payload(i)->name;
                exact_.try_emplace(name, anchors.anchors()[i].start);
                folded_.try_emplace(foldedName(name), anchors.anchors()[i].start);
            }
    }
    std::optional<Position> find(const std::u16string& name) const {
        if (const auto found = exact_.find(name); found != exact_.end())
            return found->second;
        const auto found = folded_.find(foldedName(name));
        return found != folded_.end() ? std::optional(found->second) : std::nullopt;
    }

private:
    std::unordered_map<std::u16string, Position> exact_, folded_;
};

} // namespace

DerivedData::PageValues pageValuesOf(const LayoutState& state, FlowCache& cache) {
    DerivedData::PageValues result;
    const Leaves& leaves = *state.leaves;
    std::optional<Bookmarks> bookmarks;
    std::unordered_map<BlockId, std::size_t> body; // the leaves, once a reference asks for one
    std::optional<NotePages> notes;                // once a field in one asks
    // Which leaf of the body it is, if it is one.
    const auto bodyLeafOf = [&leaves](const Leaf& leaf) -> std::optional<std::size_t> {
        constexpr std::less<const Leaf*> isBefore;
        const Leaf* first = leaves.all.data();
        if (isBefore(&leaf, first) || !isBefore(&leaf, first + leaves.all.size()))
            return {};
        return static_cast<std::size_t>(&leaf - first);
    };
    const auto numberOf = [&](const PageField& use, std::size_t page) {
        const LayoutState::Role& role = state.roles[page];
        return use.valueOf(role.number, leaves.sections[role.section]->pageNumberFormat);
    };
    const auto numberAt = [&](const PageField& use, std::size_t leaf, std::uint32_t offset) {
        return numberOf(use, pageOf(state, leaf, offset, cache));
    };
    eachPageField(state.document, leaves, [&](const Leaf& leaf, std::uint32_t offset, const Field& field) {
        const PageField use = read(field);
        if (!use.isSupported)
            return;
        FieldValue& value = result[{leaf.id(), offset}];
        if (field.spec.kind == FieldKind::NumPages) {
            value = use.valueOf(static_cast<std::uint32_t>(state.pages.size()), {});
            return;
        }
        if (field.spec.kind == FieldKind::Page) {
            if (const std::optional<std::size_t> own = bodyLeafOf(leaf)) {
                value = numberAt(use, *own, offset);
                return;
            }
            if (!notes)
                notes.emplace(state);
            if (const std::optional<std::size_t> page = notes->pageOf(leaf.id(), offset))
                value = numberOf(use, *page);
            else
                result.erase({leaf.id(), offset});
            return;
        }
        if (!bookmarks) {
            bookmarks.emplace(state.document);
            for (std::size_t i = 0; i < leaves.all.size(); ++i)
                if (leaves.all[i].paragraph)
                    body.emplace(leaves.all[i].id(), i);
        }
        const std::optional<Position> target = bookmarks->find(use.target);
        if (!target) {
            value.missingTarget = true;
            return;
        }
        if (const auto found = body.find(target->block); found != body.end())
            value = numberAt(use, found->second, target->offset);
        else
            result.erase({leaf.id(), offset});
    });
    return result;
}

DerivedData nextDerivedData(const Document& document, const LayoutState& before) {
    DerivedData result = computeDerivedData(document, before.derived);
    const DerivedData& old = before.derived;
    if (old.pageValues.empty())
        return result;
    // A field keeps its object, but may move in its paragraph. A copy of it can share the object: then they
    // go by their order.
    struct Known {
        std::vector<DerivedData::FieldPlace> places;
        std::size_t next = 0;
    };
    std::unordered_map<const Field*, Known> known;
    eachPageField(before.document, *before.leaves,
                  [&known](const Leaf& leaf, std::uint32_t offset, const Field& field) {
                      known[&field].places.emplace_back(leaf.id(), offset);
                  });
    eachPageField(document, Leaves(document),
                  [&](const Leaf& leaf, std::uint32_t offset, const Field& field) {
                      const auto found = known.find(&field);
                      if (found == known.end())
                          return;
                      Known& at = found->second;
                      const DerivedData::FieldPlace& place = at.places[at.next];
                      at.next = std::min(at.next + 1, at.places.size() - 1);
                      if (const auto value = old.pageValues.find(place); value != old.pageValues.end())
                          result.pageValues[{leaf.id(), offset}] = value->second;
                      if (const auto extra = old.extraWidth(place.first, place.second))
                          result.extraWidths[{leaf.id(), offset}] = *extra;
                  });
    return result;
}

void keepWidths(const LayoutState& state, DerivedData& derived, FlowCache& cache, bool isExact) {
    const auto widthIn = [&](const DerivedData& data, const Leaf& leaf, std::uint32_t offset) {
        const Ref<InlineContent> content = cache.content(state.document, data, leaf);
        const auto field = std::ranges::find(content->fields, offset, &InlineField::model);
        return field == content->fields.end() || field->begin == field->end
                   ? Emu{0}
                   : cache.textWidth(*content, field->begin, field->end);
    };
    eachPageField(state.document, *state.leaves,
                  [&](const Leaf& leaf, std::uint32_t offset, const Field& /*field*/) {
                      const FieldValue *old = state.derived.value(leaf.id(), offset),
                                       *now = derived.value(leaf.id(), offset);
                      if (!now)
                          return;
                      Emu& extra = derived.extraWidths[{leaf.id(), offset}];
                      if (old && *old == *now)
                          return;
                      extra = widthIn(state.derived, leaf, offset) - widthIn(derived, leaf, offset);
                      if (!isExact)
                          extra = std::max<Emu>(0, extra);
                  });
}

void addPageNumbers(DerivedData& derived, const Leaves& leaves, std::uint32_t number, NumberFormat format) {
    eachPageField(leaves, [&](const Leaf& leaf, std::uint32_t offset, const Field& field) {
        if (field.spec.kind != FieldKind::Page)
            return;
        if (const PageField use = read(field); use.isSupported)
            derived.pageValues[{leaf.id(), offset}] = use.valueOf(number, format);
    });
}

bool showsPageNumber(const Leaves& leaves) {
    bool result = false;
    eachPageField(leaves, [&](const Leaf&, std::uint32_t, const Field& field) {
        result = result || field.spec.kind == FieldKind::Page;
    });
    return result;
}

} // namespace de
