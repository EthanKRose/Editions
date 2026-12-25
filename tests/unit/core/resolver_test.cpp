#include "core/style/resolver.h"

#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <random>
#include <string>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

Style style(StyleId id, StyleKind kind, RunProps run = {}, ParagraphProps paragraph = {},
            std::optional<StyleId> basedOn = {}) {
    Style s;
    s.id = std::move(id);
    s.kind = kind;
    s.run = ref(std::move(run));
    s.paragraph = ref(std::move(paragraph));
    s.basedOn = std::move(basedOn);
    return s;
}

Document with(std::vector<Style> styles, RunProps defaultRun = {}, ParagraphProps defaultParagraph = {},
              Numbering numbering = {}) {
    StyleSheet sheet;
    for (Style& each : styles)
        sheet.styles.push_back(ref(std::move(each)));
    sheet.defaultRun = ref(std::move(defaultRun));
    sheet.defaultParagraph = ref(std::move(defaultParagraph));
    Document d = doc(p());
    d.styles = ref(std::move(sheet));
    d.numbering = ref(std::move(numbering));
    return d;
}

ParagraphProps named(StyleId id) { return only(&ParagraphProps::style, std::move(id)); }
ParagraphProps start(Emu indent) { return only(&ParagraphProps::indentStart, indent); }
RunProps sized(Emu size) { return only(&RunProps::size, size); }
RunProps boldness(bool value) { return only(&RunProps::bold, value); }

RunProps charStyled(StyleId id, std::optional<bool> direct = {}) {
    RunProps props = only(&RunProps::style, std::move(id));
    props.bold = direct;
    return props;
}

RunProps resolve(const Document& d, const ParagraphProps& paragraph, const RunProps& run = {},
                 const TablePlace& place = {}) {
    StyleResolver resolver;
    return *resolver.run(d, ref(paragraph), ref(run), place);
}

ParagraphProps paragraphOf(const Document& d, const ParagraphProps& direct, const TablePlace& place = {}) {
    StyleResolver resolver;
    return *resolver.paragraph(d, ref(direct), place);
}

// A list 1 over definition 0 whose level 0 has these properties.
Numbering list(ParagraphProps level0, std::optional<StyleId> tied = {}) {
    NumberingLevel zero;
    zero.paragraph = ref(std::move(level0));
    NumberingLevel two;
    two.level = 2;
    two.paragraph = ref(start(222));
    two.paragraphStyle = std::move(tied);
    Numbering n;
    n.abstracts.push_back({{0}, {zero, two}, {}, {}, {}});
    n.instances.push_back({{1}, {0}, {}});
    return n;
}

ParagraphProps listed(std::uint64_t id, std::optional<std::uint32_t> level = {}) {
    ParagraphProps props = only(&ParagraphProps::numbering, NumId{id});
    props.numberingLevel = level;
    return props;
}

} // namespace

TEST_CASE("toggle properties cancel out between style levels, not within a chain") {
    struct Case {
        std::optional<bool> defaults, base, derived, character, direct;
        bool expected = false;
    };
    const Case cases[] = {
        {{}, {}, {}, {}, {}, false},          {{}, true, {}, {}, {}, true},    {{}, {}, {}, true, {}, true},
        {{}, true, {}, true, {}, false},  // paragraph and character cancel out
        {{}, true, true, {}, {}, true},   // one chain: the nearest wins
        {{}, true, false, {}, {}, false}, // one chain: the nearest wins
        {{}, true, {}, false, {}, true},  // "false" in a style toggles nothing
        {{}, true, {}, true, true, true}, // direct is absolute
        {{}, true, {}, {}, false, false}, // direct is absolute
        {true, true, {}, {}, {}, true},   // true in the defaults stays
        {true, {}, {}, false, {}, true},  //
        {true, true, {}, true, false, false}, {false, true, {}, {}, {}, true},
    };
    int number = 0;
    for (const Case& c : cases) {
        INFO("case " << number++);
        RunProps defaults, base, derived, character;
        defaults.bold = c.defaults;
        base.bold = c.base;
        derived.bold = c.derived;
        character.bold = c.character;
        const Document d = with({style("Base", StyleKind::Paragraph, base),
                                 style("Derived", StyleKind::Paragraph, derived, {}, "Base"),
                                 style("Char", StyleKind::Character, character)},
                                defaults);
        CHECK(resolve(d, named("Derived"), charStyled("Char", c.direct)).bold == c.expected);
    }
}

TEST_CASE("every toggle combines by exclusive-or, double strikethrough does not") {
    using Field = std::optional<bool> RunProps::*;
    for (const Field field : {&RunProps::bold, &RunProps::boldComplex, &RunProps::italic,
                              &RunProps::italicComplex, &RunProps::caps, &RunProps::smallCaps,
                              &RunProps::strike, &RunProps::hidden, &RunProps::doubleStrike}) {
        const Document d = with({style("P", StyleKind::Paragraph, only(field, true)),
                                 style("C", StyleKind::Character, only(field, true))});
        const RunProps got = resolve(d, named("P"), charStyled("C"));
        CHECK(got.*field == (field == &RunProps::doubleStrike));
    }
}

TEST_CASE("each level of the order overrides the one before") {
    Style table = style("T", StyleKind::Table, sized(2), start(2));
    Style paragraphStyle = style("P", StyleKind::Paragraph, sized(3), start(3));
    Style character = style("C", StyleKind::Character, sized(5));
    TablePlace place;
    place.table = ref(only(&TableProps::style, "T"));
    const Document bare = with({}, sized(1), start(1));
    CHECK(resolve(bare, {}).size == 1);
    CHECK(paragraphOf(bare, {}).indentStart == 1);

    const Document d = with({table, paragraphStyle, character}, sized(1), start(1), list(start(4)));
    CHECK(resolve(d, {}, {}, place).size == 2);
    CHECK(paragraphOf(d, {}, place).indentStart == 2);
    CHECK(resolve(d, named("P"), {}, place).size == 3);
    CHECK(paragraphOf(d, named("P"), place).indentStart == 3);
    ParagraphProps item = named("P");
    item.numbering = NumId{1};
    CHECK(paragraphOf(d, item, place).indentStart == 4);
    CHECK(resolve(d, item, charStyled("C"), place).size == 5);
    RunProps direct = charStyled("C");
    direct.size = 6;
    CHECK(resolve(d, item, direct, place).size == 6);
    item.indentStart = 6;
    CHECK(paragraphOf(d, item, place).indentStart == 6);
}

TEST_CASE("a numbering level sits directly below the place that names the list") {
    ParagraphProps both = start(10);
    both.numbering = NumId{1};
    both.indentEnd = 10;
    ParagraphProps level = start(20);
    level.indentFirstLine = 20;
    level.indentEnd = 20;
    ParagraphProps parent = start(30);
    parent.indentFirstLine = 30;
    const Document d = with({style("Parent", StyleKind::Paragraph, {}, parent),
                             style("Listed", StyleKind::Paragraph, {}, both, "Parent"),
                             style("Child", StyleKind::Paragraph, {}, {}, "Listed"),
                             style("Off", StyleKind::Paragraph, {}, listed(0), "Listed")},
                            {}, {}, list(level));
    for (const char* id : {"Listed", "Child"}) {
        const ParagraphProps got = paragraphOf(d, named(id));
        CHECK(got.numbering == NumId{1});
        CHECK(got.indentStart == 10);     // the naming style's own
        CHECK(got.indentEnd == 10);       //
        CHECK(got.indentFirstLine == 20); // over the parent style
    }
    ParagraphProps direct = named("Listed");
    direct.numbering = NumId{1};
    CHECK(paragraphOf(d, direct).indentStart == 20); // named by the paragraph: over every style

    for (const ParagraphProps& none : {named("Off"), [&] {
                                           ParagraphProps props = named("Listed");
                                           props.numbering = NumId{0};
                                           return props;
                                       }()}) {
        const ParagraphProps got = paragraphOf(d, none);
        CHECK(got.numbering == NumId{0});
        CHECK(got.indentFirstLine == 30);
    }
    CHECK(paragraphOf(d, listed(99)).numbering == NumId{0});
}

TEST_CASE("the level of a list item") {
    const Document d = with({style("Tied", StyleKind::Paragraph, {}, listed(1)),
                             style("Loose", StyleKind::Paragraph, {}, listed(1))},
                            {}, {}, list(start(100), "Tied"));
    CHECK(paragraphOf(d, named("Tied")).numberingLevel == 2u);
    CHECK(paragraphOf(d, named("Tied")).indentStart == 222);
    CHECK(paragraphOf(d, named("Loose")).numberingLevel == 0u);
    ParagraphProps explicitLevel = named("Tied");
    explicitLevel.numberingLevel = 0;
    CHECK(paragraphOf(d, explicitLevel).indentStart == 100);
    CHECK(paragraphOf(d, listed(1, 700)).numberingLevel == 8u);
}

TEST_CASE("tab stops merge by position, and a clear stop removes the inherited one") {
    const auto tabs = [](std::vector<TabStop> stops) {
        return only(&ParagraphProps::tabs, std::move(stops));
    };
    const TabStop a{100, TabKind::Start, {}}, b{200, TabKind::End, {}}, c{300, TabKind::Start, {}};
    const TabStop other{200, TabKind::Center, {}}, clear{100, TabKind::Clear, {}};
    const Document d = with({style("Base", StyleKind::Paragraph, {}, tabs({c, a})),
                             style("Mid", StyleKind::Paragraph, {}, tabs({b}), "Base")});
    CHECK(paragraphOf(d, named("Mid")).tabs == std::vector<TabStop>{a, b, c});
    ParagraphProps direct = tabs({clear, other, {999, TabKind::Clear, {}}});
    direct.style = "Mid";
    CHECK(paragraphOf(d, direct).tabs == std::vector<TabStop>{other, c});
}

TEST_CASE("unknown style IDs and IDs of another kind resolve as the default style of their kind") {
    Style normal = style("Normal", StyleKind::Paragraph, sized(7));
    normal.isDefault = true;
    Style font = style("Font", StyleKind::Character, only(&RunProps::caps, true));
    font.isDefault = true;
    const Document d = with({style("Char", StyleKind::Character, sized(9)), normal, font});
    for (const char* id : {"Nope", "Char", ""}) {
        CHECK(resolve(d, named(id)).size == 7);
        CHECK(paragraphOf(d, named(id)).style == "Normal");
    }
    const RunProps got = resolve(d, {}, charStyled("Normal"));
    CHECK(got.style == "Font");
    CHECK(got.caps == true);
    CHECK(got.size == 7);
}

TEST_CASE("basedOn chains stop at a cycle and after 64 styles") {
    const Document cycle = with({style("A", StyleKind::Paragraph, sized(1), {}, "B"),
                                 style("B", StyleKind::Paragraph, boldness(true), {}, "A"),
                                 style("Self", StyleKind::Paragraph, sized(3), {}, "Self")});
    CHECK(resolve(cycle, named("A")).size == 1);
    CHECK(resolve(cycle, named("A")).bold == true);
    CHECK(resolve(cycle, named("Self")).size == 3);

    std::vector<Style> chain;
    chain.reserve(70);
    for (int i = 0; i < 70; ++i)
        chain.push_back(style("S" + std::to_string(i), StyleKind::Paragraph,
                              i == 63   ? sized(63)
                              : i == 64 ? boldness(true)
                                        : RunProps{},
                              {}, "S" + std::to_string(i + 1)));
    const RunProps got = resolve(with(chain), named("S0"));
    CHECK(got.size == 63); // the 64th style
    CHECK(got.bold == false);
}

TEST_CASE("nothing needed is left empty") {
    const Document d = with({});
    const RunProps run = resolve(d, {});
    CHECK(run.fontAscii == u"Times New Roman");
    CHECK(run.size == fromPoints(10));
    CHECK((run.style && run.fontHighAnsi && run.fontEastAsia && run.fontComplex && run.sizeComplex));
    CHECK((run.bold && run.boldComplex && run.italic && run.italicComplex && run.caps && run.smallCaps));
    CHECK((run.strike && run.doubleStrike && run.hidden && run.underline && run.color && run.highlight));
    CHECK((run.shading && run.verticalPosition && run.raise && run.letterSpacing && run.kerningFrom));
    CHECK((run.scalePercent && run.rightToLeft && run.language && run.languageEastAsia));
    CHECK((run.languageComplex && run.noSpellCheck));
    CHECK(run.underline == Underline{UnderlineStyle::None, {}});
    CHECK(run.scalePercent == 100u);

    const ParagraphProps para = paragraphOf(d, {});
    CHECK((para.style && para.alignment && para.indentStart && para.indentEnd && para.indentFirstLine));
    CHECK((para.spaceBefore && para.spaceAfter && para.spaceBeforeAuto && para.spaceAfterAuto));
    CHECK((para.contextualSpacing && para.lineSpacing && para.keepWithNext && para.keepLinesTogether));
    CHECK(para.widowControl == true); // ECMA-376 part 1, 17.3.1.44: on unless something turns it off
    CHECK((para.pageBreakBefore && para.widowControl && para.tabs && para.numbering && para.numberingLevel));
    CHECK((para.outlineLevel && para.borderTop && para.borderBottom && para.borderStart && para.borderEnd));
    CHECK((para.borderBetween && para.shading && para.rightToLeft));
    CHECK(para.outlineLevel == 9u);
}

TEST_CASE("a list label has the mark's formatting under that of the level") {
    Numbering n = list({});
    RunProps levelRun = boldness(false);
    levelRun.size = 40;
    n.abstracts[0].levels[0].run = ref(levelRun);
    const Document d = with({style("P", StyleKind::Paragraph, boldness(true))}, {}, {}, std::move(n));
    ParagraphProps item = named("P");
    item.numbering = NumId{1};
    RunProps mark = sized(30);
    mark.italic = true;
    StyleResolver resolver;
    const RunProps got = *resolver.label(d, ref(item), ref(mark));
    CHECK(got.size == 40);
    CHECK(got.bold == false);
    CHECK(got.italic == true);
    CHECK(resolver.run(d, ref(item), ref(mark))->size == 30); // level run properties format only the label
}

TEST_CASE("results are cached by identity, follow a changed sheet, and the cache is bounded") {
    const Document small = with({}, sized(1));
    Document large = small; // only the style sheet differs
    large.styles = with({}, sized(2)).styles;
    StyleResolver resolver;
    const auto paragraph = ref(ParagraphProps{});
    const auto run = ref(RunProps{});
    const Ref<RunProps> first = resolver.run(small, paragraph, run);
    CHECK(resolver.run(small, paragraph, run) == first);
    CHECK(resolver.run(large, paragraph, run)->size == 2);
    CHECK(resolver.run(small, paragraph, run)->size == 1);
    Document listless = small;
    listless.numbering = ref(list({}));
    CHECK(resolver.paragraph(small, ref(listed(1)))->numbering == NumId{0});
    CHECK(resolver.paragraph(listless, ref(listed(1)))->numbering == NumId{1});

    // Temporaries: an address is reused at once unless the cache holds the object.
    for (std::size_t i = 0; i < 3 * StyleResolver::maxCached; ++i) {
        const auto size = static_cast<Emu>(i);
        REQUIRE(resolver.run(small, paragraph, ref(sized(size)))->size == size);
        REQUIRE(resolver.cached() <= StyleResolver::maxCached);
    }
}

TEST_CASE("any style sheet and list definitions, however broken, resolve completely") {
    for (unsigned seed = 1; seed <= 500; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const auto below = [&random](unsigned n) { return static_cast<unsigned>(random() % n); };
        const auto id = [&] { return "S" + std::to_string(below(8)); };
        StyleSheet sheet;
        for (unsigned i = below(8); i > 0; --i) {
            if (below(10) == 0) {
                sheet.styles.push_back(nullptr);
                continue;
            }
            Style s = style(id(), static_cast<StyleKind>(below(4)));
            if (below(3) != 0)
                s.basedOn = id();
            s.isDefault = below(5) == 0;
            ParagraphProps props = listed(below(4), below(20));
            props.style = id();
            s.paragraph = below(8) == 0 ? nullptr : ref(props);
            if (below(8) == 0)
                s.run = nullptr;
            sheet.styles.push_back(ref(std::move(s)));
        }
        Numbering n;
        for (unsigned i = 0; i < 3; ++i) {
            AbstractNumbering a;
            a.id = {i};
            if (below(2) == 0)
                a.numStyleLink = id();
            if (below(2) == 0)
                a.styleLink = id();
            NumberingLevel level;
            level.level = below(12);
            a.levels.push_back(level);
            n.abstracts.push_back(a);
            n.instances.push_back({{i + 1}, {below(4)}, {}});
        }
        Document d = doc(p());
        d.styles = ref(std::move(sheet));
        d.numbering = ref(std::move(n));
        ParagraphProps direct = named(id());
        if (below(2) == 0)
            direct.numbering = NumId{below(5)};
        TablePlace place;
        place.table = ref(only(&TableProps::style, id()));
        StyleResolver resolver;
        CHECK(resolver.paragraph(d, ref(direct), place)->numbering.has_value());
        CHECK(resolver.run(d, ref(direct), ref(charStyled(id())), place)->size.has_value());
        CHECK(resolver.label(d, ref(direct), ref(RunProps{}), place)->bold.has_value());
        CHECK(resolver.table(d, place.table).look.has_value());
        CHECK(resolver.cell(d, ref(CellProps{}), place).gridSpan.has_value());
    }
}

TEST_CASE("a level inherited from below the naming style does not block the tied level") {
    ParagraphProps first = listed(1, 0);
    ParagraphProps second = listed(1);
    const Document d = with({style("H1", StyleKind::Paragraph, {}, first),
                             style("H2", StyleKind::Paragraph, {}, second, "H1"),
                             style("Child", StyleKind::Paragraph, {}, {}, "H2")},
                            {}, {}, list(start(100), "H2"));
    CHECK(paragraphOf(d, named("H2")).numberingLevel == 2u);
    CHECK(paragraphOf(d, named("Child")).numberingLevel == 2u);
    ParagraphProps direct = named("H2"); // a level nearer to the paragraph does count
    direct.numberingLevel = 0;
    CHECK(paragraphOf(d, direct).numberingLevel == 0u);
}

TEST_CASE("the table style takes part in the exclusive-or of toggles") {
    const Document d = with(
        {style("T", StyleKind::Table, boldness(true)), style("P", StyleKind::Paragraph, boldness(true))});
    TablePlace place;
    place.table = ref(only(&TableProps::style, "T"));
    CHECK(resolve(d, {}, {}, place).bold == true);
    CHECK(resolve(d, named("P"), {}, place).bold == false);
}

TEST_CASE("the same properties at another place do not share a cached result") {
    Style t = style("T", StyleKind::Table);
    TablePartStyle first;
    first.part = TablePart::FirstRow;
    first.paragraph = ref(start(5));
    first.run = ref(sized(5));
    t.parts.push_back(first);
    Style other = t;
    other.id = "U";
    other.parts[0].paragraph = ref(start(7));
    other.parts[0].run = ref(sized(7));
    const Document d = with({t, other});
    const auto tableOf = [](StyleId id) {
        TableProps props = only(&TableProps::style, std::move(id));
        props.look = TableLook{true, false, false, false, false, false};
        return ref(props);
    };
    const auto table = tableOf("T");
    const TablePlace top{table, 0, 2, 0, 1};
    const TablePlace below{table, 1, 2, 0, 1};
    const TablePlace elsewhere{tableOf("U"), 0, 2, 0, 1};
    const auto paragraph = ref(ParagraphProps{});
    const auto run = ref(RunProps{});
    StyleResolver resolver;
    for (int again = 0; again < 2; ++again) {
        CHECK(resolver.paragraph(d, paragraph, top)->indentStart == 5);
        CHECK(resolver.paragraph(d, paragraph, below)->indentStart == 0);
        CHECK(resolver.paragraph(d, paragraph, elsewhere)->indentStart == 7);
        CHECK(resolver.run(d, paragraph, run, top)->size == 5);
        CHECK(resolver.run(d, paragraph, run, below)->size == fromPoints(10));
        CHECK(resolver.run(d, paragraph, run, elsewhere)->size == 7);
    }
}

TEST_CASE("what is remembered about a table follows a changed style sheet") {
    const auto sheetWith = [](Emu height) {
        Style t = style("T", StyleKind::Table);
        t.row = ref(only(&RowProps::height, height));
        return with({t});
    };
    const Document low = sheetWith(1);
    Document high = low; // only the style sheet differs
    high.styles = sheetWith(2).styles;
    const TablePlace place{ref(only(&TableProps::style, "T")), 0, 1, 0, 1};
    StyleResolver resolver;
    CHECK(resolver.row(low, ref(RowProps{}), place).height == 1);
    CHECK(resolver.row(high, ref(RowProps{}), place).height == 2);
    CHECK(resolver.row(low, ref(RowProps{}), place).height == 1);
    // Temporaries: an address is reused at once unless the object is held.
    for (std::size_t i = 0; i < 2 * StyleResolver::maxCached; ++i) {
        const auto indent = static_cast<Emu>(i);
        REQUIRE(resolver.table(low, ref(only(&TableProps::indent, indent))).indent == indent);
        REQUIRE(resolver.cached() <= StyleResolver::maxCached);
    }
}

TEST_CASE("of two styles or lists with one ID the first counts") {
    Numbering n = list(start(1));
    n.instances.push_back({{1}, {7}, {}}); // a second list 1, over a definition that does not exist
    n.abstracts.push_back({{0}, {}, {}, {}, {}});
    const Document d =
        with({style("P", StyleKind::Paragraph, sized(1)), style("P", StyleKind::Paragraph, sized(2))}, {}, {},
             std::move(n));
    CHECK(resolve(d, named("P")).size == 1);
    CHECK(paragraphOf(d, listed(1)).indentStart == 1);
}

TEST_CASE("the character style of a list level formats the label, toggles by exclusive-or") {
    Numbering n = list({});
    RunProps level = charStyled("Level");
    n.abstracts[0].levels[0].run = ref(level);
    RunProps levelStyle = boldness(true);
    levelStyle.caps = true;
    levelStyle.size = 40;
    const Document d = with(
        {style("P", StyleKind::Paragraph, boldness(true)), style("Level", StyleKind::Character, levelStyle)},
        {}, {}, n);
    ParagraphProps item = named("P");
    item.numbering = NumId{1};
    StyleResolver resolver;
    const RunProps got = *resolver.label(d, ref(item), ref(RunProps{}));
    CHECK(got.caps == true);
    CHECK(got.size == 40);
    CHECK(got.bold == false); // paragraph style and level style cancel out
    CHECK(got.style == "");   // the mark's, not the level's
    CHECK(resolver.label(d, ref(item), ref(boldness(true)))->bold == true); // direct is absolute

    n.abstracts[0].levels[0].run = ref(charStyled("Level", true));
    Document forced = d;
    forced.numbering = ref(n);
    CHECK(resolver.label(forced, ref(item), ref(boldness(false)))->bold == true); // the level's direct wins
}
