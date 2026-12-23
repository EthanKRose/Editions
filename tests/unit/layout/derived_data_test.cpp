#include "layout/derived_data.h"

#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

Paragraph item(std::u16string text) {
    Paragraph result = p(std::move(text));
    result.props = ref(only(&ParagraphProps::numbering, NumId{1}));
    return result;
}

// Paragraph 1 is a caption, 2 and 4 are list items.
Document sample() {
    Document result = doc(p({r(u"Figure "), seq(), r(u"x"), field(FieldKind::Page, u"PAGE", {}, u"7")}),
                          item(u"one"), p(u"text"), item(u"two"));
    NumberingLevel level;
    level.text = u"%1.";
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    result.numbering = ref(numbering);
    return result;
}

} // namespace

TEST_CASE("list labels are found by paragraph") {
    const DerivedData derived = computeDerivedData(sample());
    REQUIRE(derived.label({2}));
    REQUIRE(derived.label({4}));
    CHECK(derived.label({2})->text == u"1.");
    CHECK(derived.label({4})->text == u"2.");
    CHECK(derived.label({1}) == nullptr);
    CHECK(derived.label({99}) == nullptr);
    CHECK(DerivedData().label({2}) == nullptr);
}

TEST_CASE("the value of a field from the pages goes before that from the text") {
    DerivedData derived = computeDerivedData(sample());
    REQUIRE(derived.value({1}, 7));
    CHECK(derived.value({1}, 7)->text == u"1");
    CHECK(derived.value({1}, 9) == nullptr); // a page number
    CHECK(derived.value({2}, 7) == nullptr);

    derived.pageValues[{BlockId{1}, 9}] = {u"12", false};
    derived.pageValues[{BlockId{1}, 7}] = {u"other", false};
    REQUIRE(derived.value({1}, 9));
    CHECK(derived.value({1}, 9)->text == u"12");
    CHECK(derived.value({1}, 7)->text == u"other");
}

TEST_CASE("labels are computed again only if a paragraph, a style or a list changed") {
    const Document before = sample();
    DerivedData old = computeDerivedData(before);
    auto marked = *old.labels; // tells labels that were kept from new ones
    marked.at({2}).text = u"kept";
    old.labels = std::make_shared<const DerivedData::Labels>(std::move(marked));
    const auto label = [&old](const Document& document) {
        const DerivedData now = computeDerivedData(document, old);
        return now.label({2}) ? now.label({2})->text : u"none";
    };
    const auto edited = [&before](std::uint64_t block, const auto& change) {
        return withBody(before, withParagraph(body(before), {block}, change));
    };
    CHECK(label(before) == u"kept");
    const auto type = [](Paragraph& paragraph) {
        paragraph = [&] {
            Paragraph result = p(u"typed");
            result.id = paragraph.id;
            result.props = paragraph.props;
            return result;
        }();
    };
    CHECK(label(edited(2, type)) == u"kept");
    CHECK(label(edited(3, type)) == u"kept");

    CHECK(label(edited(3, [](Paragraph& paragraph) { paragraph.props = item(u"").props; })) == u"1.");
    CHECK(label(edited(2, [](Paragraph& paragraph) { paragraph.props = emptyOf<ParagraphProps>(); })) ==
          u"none");
    CHECK(label(withBody(before, body(before).erase(0))) == u"1.");
    Document other = before;
    other.styles = ref(StyleSheet{});
    CHECK(label(other) == u"1.");
    other = before;
    other.numbering = ref(Numbering(*before.numbering));
    CHECK(label(other) == u"1.");
    CHECK(computeDerivedData(sample(), old).label({2})->text == u"1."); // another document
}

TEST_CASE("a paragraph that moves into a table or out of it, and nothing else, gets another label") {
    Table around = table(row(cell(p(u"first"))));
    around.props = ref(only(&TableProps::style, "Numbered"));
    Paragraph moving = p(u"moving");
    moving.id = {100};
    Document outside = doc(around, moving, p(u"end"));
    outside.numbering = sample().numbering;
    Style style;
    style.id = "Numbered";
    style.kind = StyleKind::Table;
    style.paragraph = item(u"").props;
    StyleSheet sheet;
    sheet.styles = {ref(style)};
    outside.styles = ref(sheet);

    Table wider = get<Table>(body(outside), 0); // with the same nodes in the same order
    Row changedRow = *wider.rows[0];
    Cell longer = *changedRow.cells[0];
    longer.children = longer.children.insert(1, std::vector<Block>{body(outside).at(1)});
    changedRow.cells = {ref(longer)};
    wider.rows = {ref(changedRow)};
    const Document inside = withBody(outside, body(outside).splice(0, 2, std::vector<Block>{ref(wider)}));

    CHECK_FALSE(computeDerivedData(outside).label({100}));
    CHECK(computeDerivedData(inside, computeDerivedData(outside)).label({100}));
    CHECK_FALSE(computeDerivedData(outside, computeDerivedData(inside)).label({100}));
}

TEST_CASE("labels that differ in their suffix or alignment only are new") {
    const Document before = sample();
    const DerivedData old = computeDerivedData(before);
    const auto changed = [&before](const auto& change) {
        Document document = before;
        Numbering numbering = *before.numbering;
        change(numbering.abstracts[0].levels[0]);
        document.numbering = ref(numbering);
        return document;
    };
    const Document spaced = changed([](NumberingLevel& level) { level.suffix = LabelSuffix::Space; });
    REQUIRE(computeDerivedData(spaced, old).label({2}));
    CHECK(computeDerivedData(spaced, old).label({2})->suffix == LabelSuffix::Space);
    const Document centred = changed([](NumberingLevel& level) { level.alignment = Alignment::Center; });
    REQUIRE(computeDerivedData(centred, old).label({2}));
    CHECK(computeDerivedData(centred, old).label({2})->alignment == Alignment::Center);
}

TEST_CASE("derived data of an earlier version changes nothing but the time") {
    const Document before = sample();
    const DerivedData old = computeDerivedData(before);

    // Only the comments differ: the labels are the very same.
    Document commented = before;
    commented.comments = ref(CommentTable());
    CHECK(computeDerivedData(commented, old).labels == old.labels);

    const Document after = withBody(before, body(before).replace(1, block([] {
                                                                     Paragraph plain = p(u"one");
                                                                     plain.id = {2};
                                                                     return plain;
                                                                 }())));
    DerivedData filled = old;
    filled.pageValues[{BlockId{1}, 9}] = {u"12", false};
    const DerivedData now = computeDerivedData(after, filled);
    CHECK(now.label({2}) == nullptr);
    REQUIRE(now.label({4}));
    CHECK(now.label({4})->text == u"1.");
    CHECK(now.value({1}, 7)->text == u"1");
    CHECK(now.pageValues.empty());

    Document other = before; // other numbers
    Numbering numbering = *before.numbering;
    numbering.abstracts[0].levels[0].text = u"(%1)";
    other.numbering = ref(numbering);
    CHECK(computeDerivedData(other, old).label({2})->text == u"(1)");
}
