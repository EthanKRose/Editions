#include "core/derived/list_labels.h"

#include "core/derived/number_text.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using Labels = std::vector<std::u16string>;
constexpr std::uint32_t huge = std::numeric_limits<std::uint32_t>::max();

NumberingLevel level(std::uint32_t index, NumberFormat format, std::u16string text, std::uint32_t first = 1) {
    NumberingLevel l;
    l.level = index;
    l.format = format;
    l.text = std::move(text);
    l.start = first;
    return l;
}

// "1." then "1.1", "a)" and "iv.".
std::vector<NumberingLevel> outline() {
    using enum NumberFormat;
    return {level(0, Decimal, u"%1."), level(1, Decimal, u"%1.%2"), level(2, LowerLetter, u"%3)"),
            level(3, LowerRoman, u"%4.")};
}

Numbering numbering(std::vector<NumberingLevel> levels,
                    std::vector<NumberingInstance> instances = {{{1}, {0}, {}}}) {
    Numbering n;
    n.abstracts.push_back({{0}, std::move(levels), {}, {}, {}});
    n.instances = std::move(instances);
    return n;
}

Paragraph item(std::uint32_t at, std::uint64_t id = 1) {
    Paragraph result = p(u"x");
    ParagraphProps props = only(&ParagraphProps::numbering, NumId{id});
    props.numberingLevel = at;
    result.props = ref(props);
    return result;
}

Labels texts(const Document& d) {
    Labels result;
    for (const ListLabel& label : computeListLabels(d))
        result.push_back(label.text);
    return result;
}

struct At {
    std::uint32_t level;
    std::uint64_t list = 1;
};

Labels labels(const Numbering& n, const std::vector<At>& items) {
    std::vector<Block> list;
    list.reserve(items.size());
    for (const At& each : items)
        list.push_back(block(item(each.level, each.list)));
    Document d = withBody(doc(), BlockList(list));
    d.numbering = ref(n);
    return texts(d);
}

} // namespace

TEST_CASE("number formats") {
    using enum NumberFormat;
    struct Case {
        std::uint32_t value;
        NumberFormat format;
        std::u16string expected;
    };
    const Case cases[] = {
        {7, Decimal, u"7"},
        {huge, Decimal, u"4294967295"},
        {7, DecimalZero, u"07"},
        {10, DecimalZero, u"10"},
        {1, LowerLetter, u"a"},
        {26, LowerLetter, u"z"},
        {27, LowerLetter, u"aa"},
        {53, UpperLetter, u"AAA"},
        {0, LowerLetter, u"0"},
        {huge, LowerLetter, u"4294967295"},
        {4, LowerRoman, u"iv"},
        {1999, UpperRoman, u"MCMXCIX"},
        {3888, LowerRoman, u"mmmdccclxxxviii"},
        {0, UpperRoman, u"0"},
        {huge, UpperRoman, u"4294967295"},
        {1, Ordinal, u"1st"},
        {2, Ordinal, u"2nd"},
        {3, Ordinal, u"3rd"},
        {4, Ordinal, u"4th"},
        {11, Ordinal, u"11th"},
        {112, Ordinal, u"112th"},
        {121, Ordinal, u"121st"},
        {0, CardinalText, u"Zero"},
        {1, CardinalText, u"One"},
        {21, CardinalText, u"Twenty-one"},
        {300, CardinalText, u"Three hundred"},
        {1042, CardinalText, u"One thousand forty-two"},
        {999999, CardinalText, u"Nine hundred ninety-nine thousand nine hundred ninety-nine"},
        {1000000, CardinalText, u"1000000"},
        {1, OrdinalText, u"First"},
        {12, OrdinalText, u"Twelfth"},
        {20, OrdinalText, u"Twentieth"},
        {23, OrdinalText, u"Twenty-third"},
        {100, OrdinalText, u"One hundredth"},
        {2005, OrdinalText, u"Two thousand fifth"},
        {huge, OrdinalText, u"4294967295th"},
        {5, Bullet, u""},
        {5, None, u""},
    };
    for (const Case& c : cases) {
        INFO(c.value << " in format " << static_cast<int>(c.format));
        CHECK(numberText(c.value, c.format) == c.expected);
    }
}

TEST_CASE("levels count and restart after a higher level") {
    CHECK(labels(numbering(outline()), {{0}, {1}, {1}, {2}, {3}, {3}, {3}, {3}, {0}, {1}, {2}}) ==
          Labels{u"1.", u"1.1", u"1.2", u"a)", u"i.", u"ii.", u"iii.", u"iv.", u"2.", u"2.1", u"a)"});
    // Skipped levels count as begun.
    CHECK(labels(numbering(outline()), {{1}, {0}, {1}}) == Labels{u"1.1", u"2.", u"2.1"});
}

TEST_CASE("restartAfter") {
    std::vector<NumberingLevel> levels = outline();
    levels[1].restartAfter = 0; // never
    levels[2].restartAfter = 1; // only after level 0
    levels[3].restartAfter = 9; // names a deeper level: as if not set
    CHECK(labels(numbering(levels), {{1}, {0}, {1}, {2}, {1}, {2}, {0}, {2}, {3}, {2}, {3}}) ==
          Labels{u"1.1", u"2.", u"2.2", u"a)", u"2.3", u"b)", u"3.", u"a)", u"i.", u"b)", u"i."});
}

TEST_CASE("instances of one definition continue one count, unless an override gives a start") {
    const Numbering n =
        numbering(outline(), {{{1}, {0}, {}}, {{2}, {0}, {}}, {{3}, {0}, {{0, 5, {}}, {1, 7, {}}}}});
    CHECK(labels(n, {{0, 1}, {0, 2}, {0, 3}, {0, 3}, {1, 3}, {0, 1}, {1, 3}}) ==
          Labels{u"1.", u"2.", u"5.", u"6.", u"6.7", u"7.", u"7.7"});
}

TEST_CASE("an override replaces a level") {
    const Numbering n =
        numbering(outline(), {{{1}, {0}, {{0, {}, level(0, NumberFormat::UpperRoman, u"Part %1", 3)}}}});
    CHECK(labels(n, {{0}, {0}, {1}}) == Labels{u"Part III", u"Part IV", u"IV.1"});
}

TEST_CASE("legal numbering shows all levels in digits") {
    std::vector<NumberingLevel> levels{level(0, NumberFormat::UpperRoman, u"%1."),
                                       level(1, NumberFormat::LowerLetter, u"%1.%2")};
    levels[1].legal = true;
    CHECK(labels(numbering(levels), {{0}, {0}, {1}}) == Labels{u"I.", u"II.", u"2.1"});
}

TEST_CASE("bullets and odd level texts") {
    std::vector<NumberingLevel> levels{level(0, NumberFormat::Bullet, u"\u2022"),
                                       level(1, NumberFormat::Decimal, u"%1[%2]%3%%%"),
                                       level(2, NumberFormat::None, u"(%3)")};
    CHECK(labels(numbering(levels), {{0}, {1}, {2}, {5}}) == Labels{u"\u2022", u"[1]%%%", u"()", u""});
}

TEST_CASE("hostile values give bounded text") {
    std::u16string text;
    for (int i = 0; i < 1000; ++i)
        text += u"%1\U0001F469";
    const Numbering n = numbering({level(0, NumberFormat::Decimal, text, huge)});
    const Labels got = labels(n, {{0}, {0}, {huge}});
    REQUIRE(got.size() == 3);
    CHECK(got[0].size() <= maxLabelLength);
    CHECK(got[0] == got[1]); // the count stops at the largest number
    CHECK(got[0].starts_with(u"4294967295"));
    CHECK((got[0].back() < 0xD800 || got[0].back() > 0xDBFF)); // no half of a surrogate pair
}

TEST_CASE("numStyleLink leads to the levels of the numbering style's list") {
    Numbering n;
    n.abstracts.push_back({{0}, outline(), "Outline", {}, {}});
    n.abstracts.push_back({{1}, {}, {}, "Outline", {}});
    n.instances = {{{1}, {0}, {}}, {{2}, {1}, {}}};
    Style outlineStyle;
    outlineStyle.id = "Outline";
    outlineStyle.kind = StyleKind::Numbering;
    outlineStyle.paragraph = ref(only(&ParagraphProps::numbering, NumId{1}));
    StyleSheet sheet;
    sheet.styles.push_back(ref(outlineStyle));
    Document d = doc(item(0, 2), item(0, 1), item(1, 2));
    d.numbering = ref(n);
    d.styles = ref(sheet);
    CHECK(texts(d) == Labels{u"1.", u"2.", u"2.1"}); // one definition, one count
    d.styles = ref(StyleSheet{});                    // without the style, styleLink still finds it
    CHECK(texts(d) == Labels{u"1.", u"2.", u"2.1"});
}

TEST_CASE("numStyleLink in a circle or to nothing gives no label and no crash") {
    Numbering n;
    n.abstracts.push_back({{0}, {}, "A", "B", {}});
    n.abstracts.push_back({{1}, {}, "B", "A", {}});
    n.abstracts.push_back({{2}, {}, {}, "Missing", {}});
    n.instances = {{{1}, {0}, {}}, {{2}, {1}, {}}, {{3}, {2}, {}}, {{4}, {9}, {}}};
    CHECK(labels(n, {{0, 1}, {0, 2}, {0, 3}, {0, 4}, {0, 5}}) == Labels{u"", u"", u""});
}

TEST_CASE("every story in document order, each counting on its own, tables and containers included") {
    Paragraph deleted = item(0);
    deleted.mark.marks = ref(RevisionMarks{{}, ChangeMark{}, {}});
    Document d = doc(item(0), p(u"plain"), table(row(cell(item(0)), cell(item(0)))), wrapper(item(0)),
                     contents(deleted), story(StoryKind::Footnote, item(0), item(0)),
                     story(StoryKind::Header, item(0)));
    d.numbering = ref(numbering(outline()));
    CHECK(texts(d) == Labels{u"1.", u"2.", u"3.", u"4.", u"5.", u"1.", u"2.", u"1."});
    const std::vector<ListLabel> all = computeListLabels(d);
    CHECK(all.front().paragraph == blockId(body(d).at(0)));
    CHECK(all.front().list == NumId{1});
    CHECK(all.front().suffix == LabelSuffix::Tab);
}

TEST_CASE("a label shows no number of a deeper level, even one that never restarts") {
    std::vector<NumberingLevel> levels{level(0, NumberFormat::Decimal, u"%1[%2]"),
                                       level(1, NumberFormat::Decimal, u"%2")};
    levels[1].restartAfter = 0;
    CHECK(labels(numbering(levels), {{1}, {0}}) == Labels{u"1", u"2[]"});
}

TEST_CASE("a numStyleLink that leads nowhere leaves the definition's own levels") {
    Numbering n = numbering(outline());
    n.abstracts[0].numStyleLink = "Missing";
    CHECK(labels(n, {{0}}) == Labels{u"1."});
}

TEST_CASE("only the start of a level text is read") {
    std::u16string text;
    for (int i = 0; i < 200; ++i)
        text += u"%9"; // adds nothing at level 0
    text += u'x';
    CHECK(labels(numbering({level(0, NumberFormat::Decimal, text)}), {{0}}) == Labels{u""});
}

TEST_CASE("a list named by a table style numbers the paragraphs of its part only") {
    Style t;
    t.id = "T";
    t.kind = StyleKind::Table;
    TablePartStyle first;
    first.part = TablePart::FirstRow;
    first.paragraph = ref(only(&ParagraphProps::numbering, NumId{1}));
    t.parts.push_back(first);
    StyleSheet sheet;
    sheet.styles.push_back(ref(t));
    Table two = table(row(cell(p(u"a"))), row(cell(p(u"b"))));
    TableProps props = only(&TableProps::style, "T");
    props.look = TableLook{true, false, false, false, false, false};
    two.props = ref(props);
    Document d = doc(two, p(u"after"));
    d.styles = ref(sheet);
    d.numbering = ref(numbering(outline()));
    const std::vector<ListLabel> got = computeListLabels(d);
    REQUIRE(got.size() == 1);
    CHECK(got[0].paragraph == blockId(get<Table>(body(d), 0).rows[0]->cells[0]->children.at(0)));
}

TEST_CASE("a numStyleLink chain is followed for eight links") {
    const auto chained = [](unsigned links) {
        Numbering n;
        for (unsigned i = 0; i <= links; ++i) {
            AbstractNumbering a;
            a.id = {i};
            a.styleLink = "S" + std::to_string(i);
            if (i < links)
                a.numStyleLink = "S" + std::to_string(i + 1);
            else
                a.levels = outline();
            n.abstracts.push_back(std::move(a));
        }
        n.instances = {{{1}, {0}, {}}};
        // Each numbering style names a list over the definition that carries its styleLink.
        StyleSheet sheet;
        for (unsigned i = 1; i <= links; ++i) {
            Style s;
            s.id = "S" + std::to_string(i);
            s.kind = StyleKind::Numbering;
            s.paragraph = ref(only(&ParagraphProps::numbering, NumId{i + 1}));
            sheet.styles.push_back(ref(std::move(s)));
            n.instances.push_back({{i + 1}, {i}, {}});
        }
        Document d = doc(item(0));
        d.numbering = ref(std::move(n));
        d.styles = ref(std::move(sheet));
        return texts(d);
    };
    CHECK(chained(8) == Labels{u"1."});
    CHECK(chained(9) == Labels{u""}); // too long: it leads nowhere
    CHECK(chained(800) == Labels{u""});
}
