#include "layout/flow_cache.h"

#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/layout.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// Asks for the first paragraph of a document.
struct Asked {
    FakeShaper shaper;
    std::shared_ptr<LineStore> lines;
    FlowCache cache;
    explicit Asked(std::shared_ptr<LineStore> store = std::make_shared<LineStore>())
        : lines(std::move(store)), cache(shaper, lines) {}
    explicit Asked(std::size_t bytes) : Asked(std::make_shared<LineStore>(bytes)) {}

    // Whether the lines had to be made.
    bool makes(const Document& document, Emu width = pt(100), std::uint32_t notesBefore = 0) {
        const std::size_t before = shaper.shapings;
        const Leaves leaves(document);
        const Flow flow =
            cache.get(document, computeDerivedData(document), leaves.all.at(0), width, notesBefore);
        const Ref<ParagraphLayout> again =
            FlowCache(other_)
                .get(document, computeDerivedData(document), leaves.all.at(0), width, notesBefore)
                .layout;
        CHECK(flow.layout->lines.size() == again->lines.size());
        for (std::size_t i = 0; i < again->lines.size(); ++i)
            CHECK(*flow.layout->lines[i] == *again->lines[i]);
        return shaper.shapings != before;
    }

private:
    FakeShaper other_;
};

} // namespace

TEST_CASE("lines are kept in regions of other widths that give the same ones") {
    const Document document = doc(p(u"aaa bbb ccc"));
    Asked asked;
    CHECK(asked.makes(document, pt(37)));
    CHECK_FALSE(asked.makes(document, pt(35)));
    CHECK_FALSE(asked.makes(document, pt(54)));
    CHECK(asked.makes(document, pt(34)));
    CHECK(asked.makes(document, pt(37)));
    CHECK(asked.makes(document, pt(55)));
}

TEST_CASE("text in a table is shaped once for all widths") {
    const Document document = doc(table(row(cell(p(u"aaa bbb ccc")))), p(u"ddd eee"));
    const DerivedData derived = computeDerivedData(document);
    const Leaves leaves(document);
    Asked asked;
    asked.cache.widths(document, derived, leaves.all.at(0));
    CHECK(asked.shaper.shapings == 1);
    for (const double width : {10, 20, 37, 60})
        CHECK(asked.cache.get(document, derived, leaves.all.at(0), pt(width), 0).layout->lines.back()->end ==
              11);
    CHECK(asked.shaper.shapings == 1);
    // Not outside of tables, where a paragraph seldom gets another width.
    for (const double width : {20, 40})
        asked.cache.get(document, derived, leaves.all.at(1), pt(width), 0);
    CHECK(asked.shaper.shapings == 3);
}

TEST_CASE("lines are made again only if something changed that they depend on") {
    Document document = doc(p(u"aaa bbb\tccc"));
    Asked asked;
    CHECK(asked.makes(document));
    CHECK_FALSE(asked.makes(document));
    CHECK_FALSE(asked.makes(document, pt(100), 3)); // it has no notes
    CHECK(asked.makes(document, pt(20)));
    CHECK(asked.makes(document));

    StyleSheet sheet = *document.styles;
    document.styles = ref(sheet); // new, but with nothing new in it
    CHECK_FALSE(asked.makes(document));
    sheet.defaultRun = ref(bold());
    document.styles = ref(sheet);
    CHECK(asked.makes(document));
    sheet.defaultParagraph = ref(only(&ParagraphProps::alignment, Alignment::Center));
    document.styles = ref(sheet);
    CHECK(asked.makes(document));
    Document empty = doc(p()); // only the look of the paragraph mark counts
    asked.makes(empty);
    const Document same = empty;
    sheet = {};
    sheet.defaultRun = ref(only(&RunProps::size, pt(30)));
    empty.styles = ref(sheet);
    asked.makes(empty); // nothing is shaped for it, but the lines are checked
    asked.makes(same);
    DocSettings settings;
    settings.defaultTabStop = pt(12);
    document.settings = ref(settings);
    CHECK(asked.makes(document));
}

TEST_CASE("the width of letters and kerning count for the lines") {
    Asked asked;
    const auto in = [](const RunProps& props) { return doc(p({r(u"AV", props)})); };
    CHECK(asked.makes(in({})));
    CHECK(asked.makes(in(only(&RunProps::scalePercent, 150u))));
    CHECK(asked.makes(in(only(&RunProps::kerningFrom, pt(1)))));
    CHECK(asked.makes(in(only(&RunProps::caps, true))));
}

TEST_CASE("a style that stretches text or kerns it costs new lines, and one that does neither does not") {
    Asked asked;
    Document document = doc(p({r(u"AV", only(&RunProps::style, "Wide"))}));
    const auto with = [&document](const RunProps& props) {
        Style style;
        style.id = "Wide";
        style.kind = StyleKind::Character;
        style.run = ref(props);
        StyleSheet sheet;
        sheet.styles.push_back(ref(style));
        document.styles = ref(sheet);
        return document;
    };
    CHECK(asked.makes(with({})));
    CHECK_FALSE(asked.makes(with({})));
    CHECK(asked.makes(with(only(&RunProps::scalePercent, 150u))));
    CHECK(asked.makes(with(only(&RunProps::kerningFrom, pt(1)))));
    CHECK_FALSE(asked.makes(with(only(&RunProps::kerningFrom, pt(1)))));
    CHECK(asked.makes(with(only(&RunProps::kerningFrom, pt(100)))));
}

TEST_CASE("the numbers of notes, list labels and the paragraph mark count for the lines") {
    Asked asked;
    const Document note = doc(p({obj(NoteRef{{2}, false})}));
    CHECK(asked.makes(note));
    CHECK_FALSE(asked.makes(note));
    CHECK(asked.makes(note, pt(100), 1));

    Document listed = doc(with(only(&ParagraphProps::numbering, NumId{1}), p(u"a")));
    NumberingLevel level;
    level.text = u"%1.";
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    listed.numbering = ref(numbering);
    CHECK(asked.makes(listed));
    CHECK_FALSE(asked.makes(listed));
    numbering.abstracts[0].levels[0].text = u"(%1)";
    listed.numbering = ref(numbering);
    CHECK(asked.makes(listed));
    numbering.abstracts[0].levels[0].run = ref(only(&RunProps::size, pt(30)));
    listed.numbering = ref(numbering);
    CHECK(asked.makes(listed));
}

TEST_CASE("caches with one store find the lines of each other") {
    const auto lines = std::make_shared<LineStore>();
    Asked one(lines), other(lines);
    Document document = doc(p(u"aaa bbb"));
    CHECK(one.makes(document));
    CHECK_FALSE(other.makes(document));
    document.styles = ref([] {
        StyleSheet sheet;
        sheet.defaultRun = ref(bold());
        return sheet;
    }());
    CHECK(other.makes(document));
    CHECK_FALSE(one.makes(document));
}

TEST_CASE("two threads use one store of lines") { // the tsan preset runs this too
    std::vector<Block> list;
    for (std::uint64_t i = 1; i <= 50; ++i) {
        Paragraph each = p(std::u16string(i, u'x'));
        each.id = {i};
        list.push_back(block(std::move(each)));
    }
    const Document document = withBody(doc(p()), BlockList(list));
    const DerivedData derived = computeDerivedData(document);
    const Leaves leaves(document);
    const auto lines = std::make_shared<LineStore>(20'000); // is emptied now and then
    std::atomic<int> wrong = 0;
    const auto work = [&](Emu width) {
        FakeShaper shaper, other;
        FlowCache cache(shaper, lines), alone(other);
        for (int round = 0; round < 20; ++round)
            for (const Leaf& leaf : leaves.all) {
                const Emu each = round % 2 == 0 ? width : pt(100);
                const Flow flow = cache.get(document, derived, leaf, each, 0);
                const Flow right = alone.get(document, derived, leaf, each, 0);
                if (!std::ranges::equal(flow.layout->lines, right.layout->lines, isEqual<Line>))
                    ++wrong;
            }
    };
    {
        const std::jthread one(work, pt(50)), two(work, pt(70));
    }
    CHECK(wrong == 0);
    CHECK(lines->bytes() <= 20'000);
}

TEST_CASE("the cache of lines is bounded and keeps its keys alive") {
    Asked asked(20'000);
    for (int i = 0; i < 100; ++i) {
        CHECK(asked.makes(doc(p(std::u16string(100, u'x')))));
        CHECK(asked.lines->bytes() <= 20'000);
    }
    CHECK(asked.lines->bytes() > 0);
    // Hidden text is in no line, but the cache keeps it.
    const Document hidden = doc(p({r(u"a"), r(std::u16string(5'000, u'x'), only(&RunProps::hidden, true))}));
    Asked roomy(100'000);
    CHECK(roomy.makes(hidden));
    CHECK(roomy.lines->bytes() > 10'000);
    Asked narrow(10'000);
    CHECK(narrow.makes(hidden));
    CHECK(narrow.makes(hidden)); // too large
    const Document large = doc(p(std::u16string(10'000, u'x')));
    CHECK(asked.makes(large));
    CHECK(asked.makes(large)); // larger than all of it, so it is not kept
}

TEST_CASE("a full store keeps the lines of the newest document") {
    const auto textOf = [](std::size_t version) {
        std::vector<Block> list;
        for (std::uint64_t i = 1; i <= 100; ++i) {
            Paragraph each = p(std::u16string(40, u'x'));
            each.id = {i};
            list.push_back(block(std::move(each)));
        }
        list.front() = [version] {
            Paragraph edited = p(std::u16string(version % 40 + 1, u'y'));
            edited.id = {1};
            return block(std::move(edited));
        }();
        return withBody(doc(p()), BlockList(list));
    };
    // The next version: only the first paragraph is another object.
    const auto edited = [&textOf](const Document& document, std::size_t version) {
        std::vector<Block> list;
        for (const Leaf& leaf : Leaves(document).all)
            list.push_back(*leaf.paragraph);
        list.front() = *Leaves(textOf(version)).all.front().paragraph;
        return withBody(document, BlockList(list));
    };
    // How many paragraphs had to be shaped from this one on.
    const auto pass = [](Asked& asked, const Document& document, std::size_t first = 0) {
        const std::size_t before = asked.shaper.shapings;
        const DerivedData derived = computeDerivedData(document);
        const Leaves leaves(document);
        for (std::size_t i = first; i < leaves.all.size(); ++i)
            asked.cache.get(document, derived, leaves.all[i], pt(100), 0);
        return asked.shaper.shapings - before;
    };
    Document document = textOf(0);
    Asked all(std::size_t{100} << 20U);
    CHECK(pass(all, document) == 100);
    const std::size_t needed = all.lines->bytes();

    SECTION("of one that is larger than the store, as many as fit") {
        const std::size_t most = needed * 3 / 4;
        Asked asked(most);
        CHECK(pass(asked, document) == 100);
        for (std::size_t version = 1; version < 10; ++version) {
            document = edited(document, version);
            CHECK(pass(asked, document) < 40);
            CHECK(asked.lines->bytes() <= most);
        }
    }
    SECTION("while old versions fill it") {
        const std::size_t most = needed * 5 / 4;
        Asked asked(most);
        CHECK(pass(asked, document) == 100);
        for (std::size_t version = 1; version < 200; ++version) {
            document = edited(document, version);
            const DerivedData derived = computeDerivedData(document);
            const Leaves leaves(document);
            asked.cache.get(document, derived, leaves.all.front(), pt(100), 0);
            CHECK(asked.lines->bytes() <= most);
        }
        CHECK(pass(asked, document, 1) == 0);
    }
    SECTION("and those of another document go") {
        Asked asked(needed * 5 / 4);
        pass(asked, document);
        document = textOf(5);
        CHECK(pass(asked, document) == 100);
        CHECK(pass(asked, document) == 0);
    }
}
