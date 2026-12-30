#pragma once

#include "support/headers.h"
#include "support/tables.h"

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Documents with sections and columns, on the pages of support/pages.h: a body of 100 by 50 points at 10, 10,
// so 5 lines of 20 letters.
namespace de::test {

// A section with this many columns, 10 points apart: two of them hold 9 letters each.
inline SectionProps columned(std::uint32_t count, SectionProps result = section()) {
    result.columnCount = count;
    result.columnSpacing = pt(10);
    return result;
}
inline SectionProps starting(SectionStart start, SectionProps result) {
    result.start = start;
    return result;
}
inline SectionProps continuous(SectionProps result = section()) {
    return starting(SectionStart::Continuous, std::move(result));
}

// Lines that say which one they are: "a1", "a2".
inline Paragraph named(char name, int count, ParagraphProps props = {}) {
    std::u16string text;
    for (int i = 1; i <= count; ++i) {
        text += i > 1 ? u"\n" : u"";
        text += static_cast<char16_t>(name);
        for (const char digit : std::to_string(i))
            text += static_cast<char16_t>(digit);
    }
    return with(std::move(props), p(text));
}

// ---- At random ----

// The sections with other columns and starts.
inline Document withOtherColumns(const Document& document, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    return withSections(document, [&](SectionProps& each) {
        if (pick(6) == 0)
            return;
        each.start = pick(4) != 0 ? SectionStart::Continuous : static_cast<SectionStart>(pick(4));
        each.columnCount = static_cast<std::uint32_t>(1 + pick(4));
        each.columnSpacing = pt(static_cast<double>(pick(9)));
        each.columnSeparator = pick(2) == 0;
        each.unequalColumns.reset();
        if (pick(4) == 0)
            each.unequalColumns = std::vector<Column>{{pt(static_cast<double>(15 + pick(30))), pt(5)},
                                                      {pt(static_cast<double>(15 + pick(30))), pt(5)}};
        if (pick(8) == 0)
            each.marginLeft = pt(static_cast<double>(pick(20)));
    });
}
// And more of them.
inline Document withRandomColumns(const Document& document, std::mt19937& random) {
    BlockList list = body(document);
    for (std::size_t i = 0; i < list.size(); ++i)
        if (const Block child = list.at(i); random() % 3 == 0)
            if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&child)) {
                Paragraph copy = **paragraph;
                if (!copy.mark.sectionBreak) {
                    copy.mark.sectionBreak = document.finalSection;
                    list = list.replace(i, ref(std::move(copy)));
                }
            }
    return withOtherColumns(withBody(document, list), random);
}

namespace shown {

inline std::string textOf(const PlacedFragment& item, const PlacedLine& line) {
    std::string result;
    if (item.fragment->content)
        for (const char16_t c : std::u16string_view(item.fragment->content->text)
                                    .substr(line.line->begin, line.line->end - line.line->begin))
            if (c < 128 && c != u'\n')
                result += static_cast<char>(c);
    return result;
}

// The lines of the body: "a1 a2 | a3 / b1" are two columns, and below them those of another section. A line
// of a repeated header has a star.
inline std::string columns(const PageLayout& page) {
    std::string result;
    for (std::uint32_t i = 0; i < page.columns.size(); ++i) {
        if (i > 0)
            result += page.columns[i].band == page.columns[i - 1].band ? " |" : " /";
        for (const PlacedFragment& item : page.items)
            if (item.region == RegionKind::Body && item.inColumn == i)
                for (const PlacedLine& line : item.fragment->lines)
                    result += (result.empty() ? "" : " ") + textOf(item, line) + (item.isRepeated ? "*" : "");
    }
    return result;
}

} // namespace shown

inline std::vector<std::string> columnsOn(const LayoutState& state) {
    std::vector<std::string> result;
    result.reserve(state.pages.size());
    for (const Ref<PageLayout>& page : state.pages)
        result.push_back(shown::columns(*page));
    return result;
}
inline std::vector<std::string> columnsOn(const Document& document) { return columnsOn(laidOut(document)); }

using Texts = std::vector<std::string>;

} // namespace de::test
