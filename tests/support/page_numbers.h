#pragma once

#include "core/derived/field_instruction.h"
#include "core/derived/number_text.h"
#include "layout/layout_passes.h"
#include "layout/page_numbers.h"
#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/headers.h"
#include "support/pages.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Documents with page numbers, after all passes.
namespace de::test {

// ASCII text for messages. Not by the iterators of the text: MSVC warns of that.
inline std::string narrow(std::u16string_view text) {
    std::string result;
    for (const char16_t c : text)
        result += static_cast<char>(c);
    return result;
}

inline Piece pageRef(const std::u16string& bookmark, const std::u16string& switches = {},
                     std::u16string saved = u"9") {
    return field(FieldKind::PageRef, u" PAGEREF " + bookmark + u" " + switches, bookmark, std::move(saved));
}
inline Piece pageField(const std::u16string& switches = {}) {
    return field(FieldKind::Page, u" PAGE " + switches, {}, u"9");
}
inline Piece countField(const std::u16string& switches = {}, std::u16string saved = u"9") {
    return field(FieldKind::NumPages, u" NUMPAGES " + switches, {}, std::move(saved));
}

struct Settled {
    LayoutState state;
    std::size_t passes = 0;
};
// `before`: the version whose numbers the first pass starts with.
inline Settled settled(const Document& document, FlowCache& cache, const LayoutState& before = {}) {
    LayoutJob job({}, document, nextDerivedData(document, before), cache);
    while (job.step()) {
    }
    LayoutPasses passes(job.state(), cache);
    while (passes.step()) {
    }
    return {passes.state(), passes.count()};
}
inline Settled settled(const Document& document) {
    FakeShaper shaper;
    FlowCache cache(shaper);
    return settled(document, cache);
}

// The document with fields for numbers and bookmarks at the end of some paragraphs.
inline Document withRandomNumbers(Document document, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    BlockList list = body(document);
    std::vector<BlockId> marks;
    const Leaves leaves(document);
    for (const Leaf& leaf : leaves.all) {
        if (!leaf.paragraph)
            continue;
        const BlockId id = leaf.id();
        if (pick(6) == 0)
            marks.push_back(id);
        if (pick(4) != 0)
            continue;
        const std::u16string target = u"mark" + std::u16string(pick(5), u'i');
        const Paragraph added =
            p({r(pick(2) == 0 ? u" xxxxxxxxx " : u" x "), pick(3) == 0   ? pageField()
                                                          : pick(3) == 0 ? countField()
                                                                         : pageRef(target)});
        list = withParagraph(list, id, [&](Paragraph& each) {
            const auto length = static_cast<std::uint32_t>(each.text.size());
            for (Run run : added.runs) {
                run.end += length;
                if (!each.runs.empty() && sameAttributes(each.runs.back(), run))
                    each.runs.pop_back();
                each.runs.push_back(run);
            }
            each.text += added.text;
            each.objects.insert(each.objects.end(), added.objects.begin(), added.objects.end());
        });
    }
    document = withBody(document, list);
    for (std::size_t i = 0; i < std::min<std::size_t>(marks.size(), 4); ++i) // so some have no target
        document = withBookmark(document, u"mark" + std::u16string(i, u'i'), marks[i].value);
    return document;
}

// A fault in the numbers that the pages show, or nothing. Does not use what layout says about fields. Knows
// only fields without switches.
inline std::string wrongNumber(const LayoutState& state) {
    const Paragraphs paragraphs = paragraphsOf(state.document);
    std::map<BlockId, std::map<std::uint32_t, std::size_t>> pagesOf; // of the body, by the first letter there
    std::map<BlockId, const InlineContent*> contents;
    for (std::size_t page = 0; page < state.pages.size(); ++page)
        for (const PlacedFragment& item : state.pages[page]->items)
            if (item.region == RegionKind::Body && !item.isRepeated && item.fragment->content) {
                pagesOf[item.fragment->block][item.fragment->lines.front().line->begin] = page;
                contents[item.fragment->block] = item.fragment->content.get();
            }
    const auto numberOf = [&state](std::size_t page) {
        const LayoutState::Role& role = state.roles[page];
        return numberText(role.number, state.leaves->sections[role.section]->pageNumberFormat.value_or(
                                           NumberFormat::Decimal));
    };
    std::map<std::u16string, Position> bookmarks;
    for (std::size_t i = 0; i < state.document.anchors->size(); ++i)
        bookmarks.try_emplace(state.document.anchors->payload(i)->name,
                              state.document.anchors->anchors()[i].start);
    const auto expected = [&](const Field& field, std::size_t page) -> std::optional<std::u16string> {
        if (field.spec.kind == FieldKind::Page)
            return numberOf(page);
        if (field.spec.kind == FieldKind::NumPages)
            return numberText(static_cast<std::uint32_t>(state.pages.size()), NumberFormat::Decimal);
        if (const auto target = bookmarks.find(field.spec.target);
            field.spec.kind == FieldKind::PageRef && target != bookmarks.end())
            if (const auto there = pagesOf.find(target->second.block); there != pagesOf.end()) {
                const std::uint32_t offset =
                    contents[target->second.block]->map.toDisplay(target->second.offset);
                return numberOf(std::prev(there->second.upper_bound(offset))->second);
            }
        return {};
    };
    for (std::size_t page = 0; page < state.pages.size(); ++page)
        for (const PlacedFragment& item : state.pages[page]->items) {
            if (!item.fragment->content || item.isRepeated)
                continue;
            const Paragraph& paragraph = *paragraphs.at(item.fragment->block);
            const InlineContent& content = *item.fragment->content;
            for (const InlineField& shown : content.fields) {
                if (shown.begin == shown.end || shown.begin < item.fragment->lines.front().line->begin ||
                    shown.begin >= item.fragment->lines.back().line->end)
                    continue;
                const auto before = std::u16string_view(paragraph.text).substr(0, shown.model);
                const auto object = static_cast<std::size_t>(std::ranges::count(before, u'\uFFFC'));
                const auto run = std::ranges::upper_bound(paragraph.runs, shown.model, {}, &Run::end);
                if (run->marks && run->marks->deleted) // shows what was saved
                    continue;
                const auto wanted = expected(*std::get<Ref<Field>>(paragraph.objects.at(object)), page);
                const std::u16string text = content.text.substr(shown.begin, shown.end - shown.begin);
                if (wanted && !equalIgnoringCase(text, *wanted)) // it can be in capitals
                    return "page " + std::to_string(page) + " shows " + narrow(text) + " instead of " +
                           narrow(*wanted);
            }
        }
    return {};
}

} // namespace de::test
