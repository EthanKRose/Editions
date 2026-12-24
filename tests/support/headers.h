#pragma once

#include "support/fields.h"
#include "support/pages.h"
#include "support/tables.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <utility>

// Documents with headers and footers.
namespace de::test {

// Pages of 120 by 150 points with a body of 100 by 110 at 10, 20, which holds 11 lines. Headers and footers
// are 5 points from the edge, so one line of them moves nothing.
inline SectionProps headed() {
    SectionProps result;
    result.pageWidth = pt(120);
    result.pageHeight = pt(150);
    result.marginLeft = result.marginRight = pt(10);
    result.marginTop = result.marginBottom = pt(20);
    result.marginHeader = result.marginFooter = pt(5);
    return result;
}

// The section with another member set, such as the story of a header: in doc() the first one has the ID 2.
template <class Member, class Value> SectionProps with(SectionProps section, Member member, Value value) {
    section.*member = std::move(value);
    return section;
}
inline Document inSection(Document document, SectionProps section) {
    document.finalSection = ref(std::move(section));
    return document;
}
inline Document withEvenPages(Document document) {
    DocSettings settings = *document.settings;
    settings.evenAndOddHeaders = true;
    document.settings = ref(settings);
    return document;
}
// The paragraph as the last one of a section.
inline Paragraph ending(SectionProps section, Paragraph paragraph) {
    paragraph.mark.sectionBreak = ref(std::move(section));
    return paragraph;
}

// ---- At random ----

// The document after `change(SectionProps&)` on each of its sections.
template <class Change> Document withSections(Document document, const Change& change) {
    const auto changed = [&change](const Ref<SectionProps>& section) {
        SectionProps props = *section;
        change(props);
        return props == *section ? section : ref(std::move(props));
    };
    BlockList list = body(document);
    for (const auto& [id, paragraph] : paragraphsOf(document))
        if (paragraph->mark.sectionBreak && document.stories->body()) {
            const Ref<SectionProps> next = changed(paragraph->mark.sectionBreak);
            if (next != paragraph->mark.sectionBreak)
                list = withParagraph(list, id, [&](Paragraph& each) { each.mark.sectionBreak = next; });
        }
    document.finalSection = changed(document.finalSection);
    return withBody(std::move(document), list);
}

constexpr std::uint64_t firstHeader = 900'000; // the ID of a story; three headers and then three footers

// One of them with new content: a few lines, or more than fit on a page, a table, fields.
inline Document withRandomHeader(Document document, std::uint64_t index, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    Paragraph first = pick(2) == 0
                          ? rows(static_cast<int>(1 + pick(pick(6) == 0 ? 12 : 3)))
                          : p({r(u"Page "), field(FieldKind::Page, u" PAGE ", {}, u"1"), r(u" of "),
                               field(FieldKind::NumPages, u" NUMPAGES ", {}, u"1"), r(u" pages, end "),
                               field(FieldKind::PageRef, u" PAGEREF mark ", u"mark", u"1")});
    if (pick(4) == 0)
        first = with(boxed(), first);
    BlockList content = blocks(std::move(first));
    if (pick(4) == 0)
        content = blocks(tableOf(ruled(), {30, 30}, row(cell(p(u"a b c")), cell(rows(2)))), p(u"end"));
    Story story{{firstHeader + index}, index < 3 ? StoryKind::Header : StoryKind::Footer, {}, {}};
    story.blocks = Numberer(3'000'000 + index * 1000).list(content);
    return withStory(std::move(document), std::move(story));
}

// The sections with other headers and footers, margins and numbers.
inline Document withRandomSections(const Document& document, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    return withSections(document, [&](SectionProps& each) {
        if (pick(3) == 0)
            return;
        std::optional<StoryId>* const members[] = {&each.headerDefault, &each.headerFirst, &each.headerEven,
                                                   &each.footerDefault, &each.footerFirst, &each.footerEven};
        for (std::uint64_t i = 0; i < 6; ++i)
            if (const std::size_t kind = pick(4); kind < 2)
                *members[i] =
                    kind == 0 ? std::nullopt : std::optional(StoryId{firstHeader + i / 3 * 3 + pick(3)});
        each.marginHeader = pt(static_cast<double>(pick(8)));
        each.marginFooter = pt(static_cast<double>(pick(12)));
        each.differentFirstPage = pick(3) == 0;
        each.pageNumberStart =
            pick(3) == 0 ? std::optional(static_cast<std::uint32_t>(pick(12))) : std::nullopt;
        each.pageNumberFormat = pick(3) == 0 ? NumberFormat::LowerRoman : NumberFormat::Decimal;
    });
}

inline Document withRandomHeaders(Document document, std::mt19937& random) {
    for (std::uint64_t i = 0; i < 6; ++i)
        document = withRandomHeader(std::move(document), i, random);
    if (random() % 2 == 0)
        document = withEvenPages(std::move(document));
    return withRandomSections(document, random);
}
// With a change to one thing of all that.
inline Document withChangedHeaders(Document document, std::mt19937& random) {
    switch (random() % 4) {
    case 0: {
        DocSettings settings = *document.settings;
        settings.evenAndOddHeaders = !settings.evenAndOddHeaders;
        document.settings = ref(settings);
        return document;
    }
    case 1:
        return withRandomSections(document, random);
    default: {
        const std::uint64_t index = random() % 6;
        return document.stories->find({firstHeader + index}) ? withRandomHeader(document, index, random)
                                                             : withRandomSections(document, random);
    }
    }
}

namespace shown {

// The lines in a region of the page with the place of each from its top: "head@5 more@15".
inline std::string in(const PageLayout& page, RegionKind region) {
    std::ostringstream out;
    for (const PlacedFragment& item : page.items)
        for (const PlacedLine& line : item.fragment->lines) {
            if (item.region != region)
                continue;
            out << (out.tellp() > 0 ? " " : "");
            if (item.fragment->content)
                for (const char16_t c : std::u16string_view(item.fragment->content->text)
                                            .substr(line.line->begin, line.line->end - line.line->begin))
                    out << (c < 128 && c != u'\n' ? std::string(1, static_cast<char>(c)) : "");
            out << '@' << toPoints(item.origin.y + line.y);
        }
    return out.str();
}
inline std::string header(const LayoutState& state, std::size_t page) {
    return in(*state.pages.at(page), RegionKind::Header);
}
inline std::string footer(const LayoutState& state, std::size_t page) {
    return in(*state.pages.at(page), RegionKind::Footer);
}

} // namespace shown

} // namespace de::test
