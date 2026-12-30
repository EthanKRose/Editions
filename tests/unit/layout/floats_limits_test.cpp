#include "layout/page_builder.h"

#include "support/columns.h"
#include "support/floats.h"
#include "support/notes.h"
#include "support/pages.h"
#include "support/tables.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

// What a key beside a float lays out again, and files with floats that nobody would make.

using namespace de;
using namespace de::test;

namespace {

SectionProps wide() {
    SectionProps result = section(340, 200);
    result.marginTop = result.marginBottom = pt(30);
    result.marginHeader = result.marginFooter = pt(5);
    return result;
}
std::u16string words(int count) {
    std::u16string result;
    for (int i = 0; i < count; ++i)
        result += u"abcd ";
    return result;
}

// Pages of 14 lines, one paragraph of seven lines after the other, some with a float.
Document longText(std::size_t paragraphs) {
    std::vector<Block> list;
    for (std::size_t i = 0; i < paragraphs; ++i) {
        Paragraph each = i % 4 == 1
                             ? p({r(words(5)), floating(100, 35, WrapMode::Square, 90, 5), r(words(50))})
                             : p(words(84));
        each.id = {i + 1};
        list.push_back(block(std::move(each)));
    }
    return inSection(withBody(doc(p()), BlockList(list)), wide());
}
Document typed(const Document& document, std::uint64_t id, const std::u16string& more) {
    return withBody(document, withParagraph(body(document), {id}, [&more](Paragraph& each) {
                        each.text += more;
                        each.runs.back().end += static_cast<std::uint32_t>(more.size());
                    }));
}

Emu largest() { return std::numeric_limits<Emu>::max(); }
Emu smallest() { return std::numeric_limits<Emu>::min(); }

// With every length at a limit.
std::vector<Image> extremes() {
    std::vector<Image> result;
    for (const WrapMode wrap : {WrapMode::Square, WrapMode::TopAndBottom, WrapMode::InFront}) {
        for (const auto& [width, height] :
             {std::pair{largest(), largest()}, std::pair{largest(), Emu{1}}, std::pair{Emu{1}, largest()},
              std::pair{Emu{0}, Emu{0}}, std::pair{smallest(), smallest()}, std::pair{pt(30), pt(20)}})
            for (const Emu length : {largest(), smallest(), Emu{0}}) {
                Image each = floated(1, 1, wrap);
                each.width = width;
                each.height = height;
                result.push_back(relaid(std::move(each), [length](FloatLayout& layout) {
                    layout.horizontal.offset = layout.vertical.offset = length;
                    layout.distanceLeft = layout.distanceRight = length;
                    layout.distanceTop = layout.distanceBottom = length;
                }));
            }
    }
    return result;
}

} // namespace

TEST_CASE("typing beside a float lays out only what changed") {
    const Document document = longText(260);
    FakeShaper shaper;
    FlowCache cache(shaper);
    LayoutState state = layoutAll(document, computeDerivedData(document), shaper);
    REQUIRE(state.pages.size() >= 100);
    // At the float in the middle, above one, below one, and a line more and less.
    for (const std::uint64_t id : {130U, 129U, 131U}) {
        INFO("paragraph " << id);
        const Document next = typed(document, id, u"x");
        LayoutJob job(state, next, computeDerivedData(next, state.derived), cache);
        while (job.step()) {
        }
        CHECK(job.state() == layoutAll(next, computeDerivedData(next), shaper));
        const auto isOld = [&state](const Ref<PageLayout>& page) {
            return std::ranges::find(state.pages, page) != state.pages.end();
        };
        CHECK(std::ranges::count_if(job.state().pages, isOld) + 3 >=
              static_cast<std::ptrdiff_t>(state.pages.size()));
    }
}

TEST_CASE("a page with columns of one height is made in steps, one trial in each") {
    // The section ends in the middle of the page, so that its columns are balanced.
    const Document document =
        inSection(doc(ending(columned(2), named('a', 7)), p(u"z")), continuous(columned(2)));
    FakeShaper shaper;
    FlowCache cache(shaper);
    LayoutJob job(LayoutState(), document, computeDerivedData(document), cache);
    std::size_t steps = 1;
    while (job.step())
        ++steps;
    CHECK(job.state().pages.size() == 1);
    CHECK(steps > 3);
}

TEST_CASE("a hidden float is not on the page, and its text goes on without it") {
    Piece gone = floating(50, 50);
    gone.run.props = ref(only(&RunProps::hidden, true));
    const Document document = doc(p({r(u"ab"), gone, r(u"cd")}));
    const LayoutState state = laidOut(document);
    CHECK(state.pages.at(0)->floats.empty());
    CHECK(state.pages.at(0)->items.at(0).fragment->lines.size() == 1);
}

TEST_CASE("floats of any size, at any place and distance, wherever they are, keep the text") {
    const std::vector<Image> all = extremes();
    for (std::size_t i = 0; i < all.size(); ++i)
        for (int where = 0; where < 7; ++where) {
            INFO("float " << i << " in " << where);
            const Piece one = obj(all[i]), other = obj(all[(i * 7 + 3) % all.size()]);
            const Paragraph text = p({r(u"ab "), one, r(words(30)), other, r(u"cd")});
            Document document;
            switch (where) {
            case 0:
                document = inSection(doc(p(words(20)), text, p(u"e")), wide());
                break;
            case 1:
                document = inSection(doc(p(words(20)), text, p(u"e")), columned(3));
                break;
            case 2: // in a header row that repeats
                document =
                    inSection(doc(fixedTable({100, 100}, with(headerRow(), row(cell(text), cell(p(u"b")))),
                                             row(cell(p(words(200))), cell(text))),
                                  p(u"e")),
                              wide());
                break;
            case 3: { // merged down rows
                const Cell first = with(only(&CellProps::verticalMerge, VerticalMerge::Start), cell(text)),
                           rest = with(only(&CellProps::verticalMerge, VerticalMerge::Continue), cell(p()));
                document = inSection(
                    doc(fixedTable({100, 100}, row(first, cell(p(u"b"))), row(rest, cell(text))), p(u"e")),
                    wide());
                break;
            }
            case 4: { // in a note
                document = withNote(inSection(doc(p({r(u"x"), noteRef(1)}), p(words(150))), wide()), 1,
                                    blocks(text));
                break;
            }
            default: { // in a header, or in a cell of a footer
                SectionProps props = wide();
                (where == 5 ? props.headerDefault : props.footerDefault) = StoryId{2};
                const StoryKind kind = where == 5 ? StoryKind::Header : StoryKind::Footer;
                document = where == 5
                               ? doc(p(words(200)), story(kind, text))
                               : doc(p(words(200)), story(kind, fixedTable({100}, row(cell(text))), p()));
                document = inSection(document, props);
            }
            }
            const LayoutState state = laidOut(document);
            CHECK(state.isComplete());
            CHECK(state.pages.size() <= 40);
            CHECK(FloatsCheck(state).problem() == "");
        }
}
