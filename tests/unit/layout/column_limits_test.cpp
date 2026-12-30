#include "support/columns.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <random>
#include <utility>
#include <vector>

// Columns and sections of files that say anything: layout ends, and no text is lost.

using namespace de;
using namespace de::test;

namespace {

constexpr Emu most = std::numeric_limits<Emu>::max(), least = std::numeric_limits<Emu>::min();

// Whether each letter of the body is on the pages once.
bool hasAllText(const LayoutState& state) {
    std::map<BlockId, std::uint32_t> ends;
    for (const Ref<PageLayout>& page : state.pages)
        for (const PlacedFragment& item : page->items)
            for (const PlacedLine& line : item.fragment->lines) {
                if (line.line->begin != ends[item.fragment->block])
                    return false;
                ends[item.fragment->block] = line.line->end;
            }
    return std::ranges::all_of(paragraphsOf(state.document), [&ends](const auto& each) {
        return ends[each.first] == each.second->text.size();
    });
}

void checkSection(const SectionProps& props) {
    const LayoutState state = laidOut(inSection(
        doc(ending(props, named('a', 9)), p(std::u16string(30, u'x')), named('b', 3)), continuous(props)));
    REQUIRE(state.isComplete());
    CHECK(hasAllText(state));
    for (const Ref<PageLayout>& page : state.pages) {
        CHECK_FALSE(page->items.empty());
        CHECK(page->columns.size() <= 90);
        for (const BodyColumn& column : page->columns) {
            CHECK(column.rect.width > 0);
            CHECK(column.rect.x >= 0);
            CHECK(column.rect.x < page->width);
        }
    }
}

} // namespace

TEST_CASE("numbers and widths of columns that make no sense") {
    for (const std::uint32_t count : {0U, 1U, 2U, 45U, 46U, 0xFFFFFFFFU})
        for (const Emu space : {least, Emu{-1}, Emu{0}, Emu{1}, pt(50), pt(99), pt(100), most}) {
            INFO(count << " columns, " << space << " apart");
            SectionProps props = columned(count);
            props.columnSpacing = space;
            checkSection(props);
        }
    for (const Emu width : {least, Emu{0}, Emu{1}, pt(3), pt(60), most})
        for (const Emu space : {least, Emu{0}, pt(5), most})
            for (const std::size_t count : {0U, 1U, 2U, 45U, 5000U}) {
                INFO(count << " columns, " << width << " wide, " << space << " apart");
                SectionProps props = section();
                props.unequalColumns = std::vector<Column>(count, Column{width, space});
                checkSection(props);
                if (count > 1) { // and one between them that does make sense
                    props.unequalColumns->at(1) = {pt(20), pt(5)};
                    checkSection(props);
                }
            }
}

TEST_CASE("columns on a page whose margins leave no room") {
    for (const Emu margin : {pt(59), pt(60), pt(1000), most}) {
        SectionProps props = columned(3);
        props.marginLeft = props.marginRight = props.marginTop = props.marginBottom = margin;
        checkSection(props);
    }
}

TEST_CASE("columns of one letter") {
    SectionProps props = columned(45);
    props.columnSpacing = pt(1);
    const Document document = inSection(
        doc(ending(props, p(std::u16string(3000, u'x'))), p(std::u16string(300, u'x'))), continuous(props));
    const LayoutState state = laidOut(document);
    CHECK(hasAllText(state));
    CHECK(state.pages.size() <= 3300 / (45 * 5) + 2);
}

TEST_CASE("a hundred continuous sections on a page") {
    std::vector<Block> list;
    const ParagraphProps low =
        only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, pt(0.1)});
    for (std::uint64_t i = 0; i < 300; ++i) {
        Paragraph each =
            ending(continuous(columned(1 + static_cast<std::uint32_t>(i % 4))), named('a', 4, low));
        each.id = {i + 1};
        list.push_back(block(std::move(each)));
    }
    Paragraph last = p();
    last.id = {1000};
    list.push_back(block(std::move(last)));
    const LayoutState state = laidOut(withBody(pages(p()), BlockList(list)));
    CHECK(hasAllText(state));
    CHECK(state.pages.size() <= 3);
    CHECK(state.pages.at(0)->columns.back().band >= 100);
    // And lines without any height.
    const ParagraphProps flat = only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, 1});
    const LayoutState none =
        laidOut(inSection(doc(ending(columned(2), named('a', 9, flat)),
                              ending(continuous(columned(3)), named('b', 9, flat)), named('c', 1)),
                          continuous()));
    CHECK(hasAllText(none));
    CHECK(none.pages.size() == 1);
}

TEST_CASE("thousands of empty pages that come and go") {
    std::vector<Block> list;
    const auto add = [&list](Paragraph each) {
        each.id = {list.size() + 1};
        list.push_back(block(std::move(each)));
    };
    for (int i = 0; i < 4000; ++i)
        add(ending(starting(SectionStart::OddPage, section()), p(u"a")));
    add(p());
    const Document document = withBody(pages(p()), BlockList(list));
    FakeShaper shaper;
    FlowCache cache(shaper);
    const LayoutState before = laidOut(document);
    CHECK(before.pages.size() == 4000 + 3999 + 1);
    // Each second section begins on an even page now, and so all pages behind the first are others.
    SectionProps even = starting(SectionStart::EvenPage, section());
    const Document changed = withBody(document, withParagraph(body(document), {1}, [&](Paragraph& each) {
                                          each.mark.sectionBreak = ref(even);
                                      }));
    LayoutJob job(before, changed, before.derived, cache);
    while (job.step()) {
    }
    CHECK(job.state().roles.front().number == 2);
    CHECK(job.state().pages.size() == 4000 + 3998 + 1);
}

TEST_CASE("lines higher than the page, in columns and below another section") {
    const ParagraphProps high =
        only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, pt(80)});
    const LayoutState state =
        laidOut(inSection(doc(ending(columned(2), named('a', 3, high)),
                              ending(continuous(columned(2)), named('b', 1)), named('c', 3, high)),
                          continuous(columned(2))));
    CHECK(hasAllText(state));
    CHECK(columnsOn(state) == Texts{"a1 | a2", "a3 |", "b1 |", "c1 | c2", "c3 |"});
    // A row that never fits.
    const LayoutState rows =
        laidOut(inSection(doc(ending(section(), named('a', 1)),
                              fixedTable({20}, with(headerRow(), row(cell(p(u"h")))),
                                         with(rowHeight(500, HeightRule::Exactly), row(cell(p(u"b")))),
                                         with(wholeRow(), row(cell(named('c', 12))))),
                              p(u"e")),
                          continuous(columned(2))));
    CHECK(rows.isComplete());
    CHECK(rows.pages.size() < 8);
}

TEST_CASE("a very long paragraph in columns of different widths takes time by its length") {
    SectionProps props = section(100, 20);
    props.unequalColumns = std::vector<Column>{{pt(5), pt(5)}, {pt(10), pt(5)}};
    const auto timeOf = [&props](std::size_t letters) {
        const auto start = std::chrono::steady_clock::now();
        const LayoutState state = laidOut(inSection(doc(p(std::u16string(letters, u'x'))), props));
        CHECK(hasAllText(state));
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    // Four times the text: about 4 times the time, and 16 times if each column broke all of the rest again.
    const double quarter = timeOf(25'000);
    CHECK(timeOf(100'000) < 10 * quarter);
}

TEST_CASE("random sections of a damaged file keep all text") {
    std::mt19937 random(1); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    for (int round = 0; round < 300; ++round) {
        INFO("round " << round);
        const auto length = [&] {
            const Emu all[] = {least, -1, 0, 1, pt(1), pt(7), pt(20), pt(60), pt(200), most};
            return all[pick(std::size(all))];
        };
        const auto props = [&] {
            SectionProps result = section();
            result.start = static_cast<SectionStart>(pick(4));
            for (std::optional<Emu> SectionProps::* const field :
                 {&SectionProps::pageWidth, &SectionProps::pageHeight, &SectionProps::marginTop,
                  &SectionProps::marginBottom, &SectionProps::marginLeft, &SectionProps::marginRight,
                  &SectionProps::gutter, &SectionProps::columnSpacing})
                if (pick(12) == 0)
                    result.*field = length();
            result.columnCount = static_cast<std::uint32_t>(pick(5) == 0 ? random() : pick(6));
            if (pick(3) == 0) {
                result.unequalColumns.emplace();
                for (std::size_t i = pick(5); i > 0; --i)
                    result.unequalColumns->push_back({length(), length()});
            }
            result.columnSeparator = pick(2) == 0;
            result.pageNumberStart =
                pick(4) == 0 ? std::optional(static_cast<std::uint32_t>(random())) : std::nullopt;
            return result;
        };
        const auto text = [&] {
            ParagraphProps look;
            look.keepWithNext = pick(3) == 0;
            look.keepLinesTogether = pick(3) == 0;
            look.widowControl = pick(2) == 0;
            look.pageBreakBefore = pick(9) == 0;
            look.spaceBefore = pick(4) == 0 ? length() : 0;
            if (pick(6) == 0)
                look.lineSpacing = LineSpacing{LineSpacingRule::Exactly, length()};
            return pick(6) == 0
                       ? with(look,
                              p({r(u"x"), obj(Break{pick(2) == 0 ? BreakKind::Page : BreakKind::Column})}))
                       : named('a', static_cast<int>(1 + pick(9)), look);
        };
        const LayoutState state =
            laidOut(inSection(doc(text(), ending(props(), text()), text(), ending(props(), text()),
                                  ending(props(), text()), text()),
                              props()));
        REQUIRE(state.isComplete());
        REQUIRE(hasAllText(state));
        REQUIRE(state.pages.size() < 200);
    }
}
