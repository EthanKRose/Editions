#include "core/commands/table_grid.h"
#include "core/derived/list_labels.h"
#include "core/style/default_document.h"
#include "core/style/overlay.h"
#include "core/style/shown_border.h"
#include "io/base/shown_text.h"
#include "io/rtf/rtf_exporter.h"
#include "io/rtf/rtf_look_writer.h"
#include "property/start_document.h"
#include "support/docx_file.h"
#include "support/rtf.h"
#include "support/text_files.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

// What is written and read again is the same document, as far as RTF goes (SPEC 8.5).

namespace {

using Random = std::mt19937;

bool oneIn(Random& random, unsigned count) { return random() % count == 0; }
Emu twips(Random& random, int most) {
    return fromTwips(static_cast<int>(random() % static_cast<unsigned>(most)));
}
template <class T> T oneOf(Random& random, const std::vector<T>& all) { return all[random() % all.size()]; }

// Often one of a few lengths. The reader leaves out what the style, the list or the defaults say already,
// which goes wrong only if they say the same.
Emu someLength(Random& random, int least, int most) {
    if (oneIn(random, 2))
        return fromTwips(oneOf(random, std::vector{0, 360, 720}));
    return fromTwips(least + static_cast<int>(random() % static_cast<unsigned>(most - least)));
}

Color someColor(Random& random) {
    if (oneIn(random, 4))
        return {};
    return {false, oneOf<std::uint32_t>(random, {0x000000, 0xFF0000, 0x123456, 0xFFFFFF})};
}
Shading someShading(Random& random) {
    if (oneIn(random, 2))
        return {ShadingPattern::Clear, 0, {}, someColor(random)};
    if (oneIn(random, 2))
        return {ShadingPattern::Solid, 0, someColor(random), someColor(random)};
    return {ShadingPattern::Percent, static_cast<std::uint8_t>(1 + random() % 99), someColor(random),
            someColor(random)};
}
Border someBorder(Random& random) {
    if (oneIn(random, 5))
        return {};
    return {static_cast<BorderStyle>(1 + random() % 9), static_cast<std::uint32_t>(1 + random() % 96),
            fromTwips(20 * static_cast<std::int64_t>(random() % 31)), someColor(random)};
}
std::u16string someFont(Random& random) {
    return oneOf<std::u16string>(random,
                                 {u"Arial", u"Georgia", u"Symbol", u"\u6E38\u660E\u671D", u"A {\\B}"});
}

RunProps someRun(Random& random, bool hasFonts = true) {
    RunProps result;
    const auto flag = [&](std::optional<bool>& into, unsigned rare) {
        if (oneIn(random, rare))
            into = oneIn(random, 2);
    };
    for (auto* each : {&result.bold, &result.boldComplex, &result.italic, &result.italicComplex})
        flag(*each, 4);
    for (auto* each : {&result.caps, &result.smallCaps, &result.strike, &result.doubleStrike, &result.hidden,
                       &result.rightToLeft, &result.noSpellCheck})
        flag(*each, 8);
    if (hasFonts)
        for (auto* each :
             {&result.fontAscii, &result.fontHighAnsi, &result.fontEastAsia, &result.fontComplex})
            if (oneIn(random, 6))
                *each = someFont(random);
    for (auto* each : {&result.size, &result.sizeComplex})
        if (oneIn(random, 6))
            *each = fromPoints(1) / 2 * static_cast<Emu>(oneIn(random, 2) ? 24 : 2 + random() % 200);
    if (oneIn(random, 8))
        result.underline = Underline{static_cast<UnderlineStyle>(random() % 9), someColor(random)};
    if (oneIn(random, 6))
        result.color = someColor(random);
    if (oneIn(random, 8))
        result.highlight = static_cast<Highlight>(random() % 17);
    if (oneIn(random, 8))
        result.shading = someShading(random);
    if (oneIn(random, 8))
        result.verticalPosition = static_cast<VerticalPosition>(random() % 3);
    if (oneIn(random, 10))
        result.raise = fromPoints(1) / 2 * (static_cast<Emu>(random() % 40) - 20);
    if (oneIn(random, 10))
        result.letterSpacing = fromTwips(static_cast<int>(random() % 100) - 50);
    if (oneIn(random, 10))
        result.kerningFrom = fromPoints(static_cast<int>(random() % 20));
    if (oneIn(random, 10))
        result.scalePercent = 1 + static_cast<std::uint32_t>(random() % 600);
    for (auto* each : {&result.language, &result.languageEastAsia, &result.languageComplex})
        if (oneIn(random, 10))
            *each = oneOf<std::string>(random, {"en-US", "de-DE", "ja-JP", "he-IL"});
    return result;
}

ParagraphProps someParagraphProps(Random& random) {
    ParagraphProps result;
    if (oneIn(random, 4))
        result.alignment = static_cast<Alignment>(random() % 5);
    for (auto* each : {&result.indentStart, &result.indentEnd, &result.indentFirstLine})
        if (oneIn(random, 6))
            *each = someLength(random, -1000, 2000);
    for (auto* each : {&result.spaceBefore, &result.spaceAfter})
        if (oneIn(random, 6))
            *each = someLength(random, 0, 1000);
    for (auto* each :
         {&result.spaceBeforeAuto, &result.spaceAfterAuto, &result.contextualSpacing, &result.keepWithNext,
          &result.keepLinesTogether, &result.pageBreakBefore, &result.widowControl, &result.rightToLeft})
        if (oneIn(random, 8))
            *each = oneIn(random, 2);
    if (oneIn(random, 6)) {
        const auto rule = static_cast<LineSpacingRule>(random() % 3);
        const int value = 1 + static_cast<int>(random() % 900);
        result.lineSpacing = LineSpacing{rule, rule == LineSpacingRule::Multiple ? value : fromTwips(value)};
    }
    if (oneIn(random, 6)) {
        std::vector<TabStop> tabs;
        for (int i = 1; i <= 4; ++i)
            if (oneIn(random, 2))
                tabs.push_back({fromTwips(700 * static_cast<std::int64_t>(i)),
                                static_cast<TabKind>(random() % 6), static_cast<TabLeader>(random() % 6)});
        result.tabs = std::move(tabs);
    }
    if (oneIn(random, 8))
        result.outlineLevel = static_cast<std::uint32_t>(random() % 10);
    for (auto* each : {&result.borderTop, &result.borderBottom, &result.borderStart, &result.borderEnd,
                       &result.borderBetween})
        if (oneIn(random, 10))
            *each = someBorder(random);
    if (oneIn(random, 10))
        result.shading = someShading(random);
    return result;
}

std::u16string someText(Random& random) {
    std::u16string result;
    for (std::size_t left = random() % 5; left > 0; --left)
        result += oneOf<std::u16string>(random, {u"word",   u" ",          u"1",      u"-2 ",    u"\\",
                                                 u"{",      u"}",          u"\t",     u"\n",     u"\u00E9",
                                                 u"\u4E2D", u"\U0001F600", u"\u00A0", u"\u2011", u"\u05D0",
                                                 u";",      u"?",          u"\\par",  u"\uF0B7", u"\u200E"});
    return result;
}

const std::vector<StyleId>& styleNames() {
    static const std::vector<StyleId> names{"Normal", "Heading1", "Mine", "Other"};
    return names;
}

Blob picture() {
    const std::string file = pngFile();
    const auto bytes = bytesOf(file);
    return Blob({bytes.begin(), bytes.end()});
}

Paragraph someParagraph(Random& random) {
    std::vector<Piece> pieces;
    for (std::size_t left = random() % 5; left > 0; --left) {
        RunProps props = someRun(random);
        if (oneIn(random, 6))
            props.style = "Sign";
        Piece piece = r(someText(random), props);
        if (oneIn(random, 12)) {
            props.symbolFont = oneOf<std::u16string>(random, {u"Wingdings", u"Symbol", u"MT Extra"});
            piece = r(oneOf<std::u16string>(random, {u"\uF0FC", u"\uF0B7\uF020"}), props);
        } else if (oneIn(random, 12)) {
            Image image;
            image.blob = picture();
            image.pixelWidth = image.pixelHeight = 1;
            image.width = fromTwips(1 + static_cast<int>(random() % 9000));
            image.height = fromTwips(1 + static_cast<int>(random() % 9000));
            image.altText = someText(random);
            piece = obj(image);
        } else if (oneIn(random, 12)) {
            piece = obj(Break{static_cast<BreakKind>(random() % 2)});
        }
        if (oneIn(random, 6))
            piece.run.link =
                ref(Link{oneIn(random, 3) ? u"" : u"https://e.example/\"a\\b?c=1&d=2",
                         oneIn(random, 2) ? u"place" : u"", oneIn(random, 2) ? u"a \"tip\"" : u""});
        else if (oneIn(random, 3) && !pieces.empty())
            piece.run.link = pieces.back().run.link;
        pieces.push_back(piece);
    }
    Paragraph result = p(pieces);
    ParagraphProps props = someParagraphProps(random);
    if (oneIn(random, 3))
        props.style = oneOf(random, styleNames());
    if (oneIn(random, 3)) {
        props.numbering = NumId{random() % 4};
        props.numberingLevel = static_cast<std::uint32_t>(random() % 4);
    }
    result.props = ref(std::move(props));
    if (oneIn(random, 4))
        result.mark.props = ref(someRun(random));
    return result;
}

Ref<Numbering> someLists(Random& random) {
    Numbering result;
    for (std::uint64_t id = 1; id <= 2; ++id) {
        AbstractNumbering made;
        made.id = {id};
        for (std::uint32_t i = 0; i < 9; ++i) {
            NumberingLevel level;
            level.level = i;
            level.format = static_cast<NumberFormat>(random() % 11);
            level.text =
                oneOf<std::u16string>(random, {u"%1.", u"\uF0B7", u"(%1;%2)", u"\\{%3}", u"", u"\u2022"});
            level.start = static_cast<std::uint32_t>(random() % 5);
            level.legal = oneIn(random, 5);
            if (oneIn(random, 5))
                level.restartAfter = 0U;
            level.suffix = static_cast<LabelSuffix>(random() % 3);
            level.alignment = static_cast<Alignment>(random() % 3);
            ParagraphProps look = someParagraphProps(random);
            look.indentStart = fromTwips(360 * static_cast<std::int64_t>(i));
            level.paragraph = ref(std::move(look));
            level.run = ref(someRun(random));
            if (oneIn(random, 6))
                level.paragraphStyle = oneOf(random, styleNames());
            made.levels.push_back(std::move(level));
        }
        result.abstracts.push_back(std::move(made));
    }
    result.instances = {{{1}, {1}, {}}, {{2}, {2}, {}}, {{3}, {1}, {}}};
    LevelOverride change;
    change.level = 1;
    change.start = 7;
    if (oneIn(random, 2)) {
        change.definition = result.abstracts.back().levels[1];
        change.definition->level = 1;
    }
    result.instances.back().overrides.push_back(std::move(change));
    return ref(std::move(result));
}

Table someTable(Random& random) {
    Table result;
    const std::size_t columns = 1 + random() % 4;
    for (std::size_t i = 0; i < columns; ++i)
        result.grid.push_back(fromTwips(100 + static_cast<int>(random() % 2000)));
    TableProps props;
    for (auto* each : {&props.borderTop, &props.borderBottom, &props.borderStart, &props.borderEnd,
                       &props.borderInsideH, &props.borderInsideV})
        if (oneIn(random, 2))
            *each = someBorder(random);
    for (auto* each : {&props.marginTop, &props.marginBottom, &props.marginStart, &props.marginEnd})
        if (oneIn(random, 3))
            *each = twips(random, 300);
    if (oneIn(random, 4))
        props.indent = twips(random, 500);
    if (oneIn(random, 4))
        props.alignment = static_cast<Alignment>(random() % 3);
    if (oneIn(random, 4))
        props.rightToLeft = true;
    if (oneIn(random, 2))
        props.fixedLayout = oneIn(random, 2);
    if (oneIn(random, 4))
        props.width = TableWidth{WidthKind::Percent, 5000};
    result.props = ref(props);
    for (std::size_t rows = 1 + random() % 3; rows > 0; --rows) {
        Row line;
        RowProps look;
        std::size_t column = 0;
        if (columns > 1 && oneIn(random, 6)) {
            look.gridBefore = 1U;
            column = 1;
        }
        if (oneIn(random, 4)) {
            look.height = twips(random, 900) + fromTwips(1);
            look.heightRule = oneIn(random, 2) ? HeightRule::Exactly : HeightRule::AtLeast;
        }
        if (oneIn(random, 4))
            look.cantSplit = true;
        if (oneIn(random, 4))
            look.repeatAsHeader = true;
        line.props = ref(look);
        while (column < columns) {
            Cell cell;
            CellProps own;
            const std::size_t span = 1 + random() % (columns - column);
            if (span > 1)
                own.gridSpan = static_cast<std::uint32_t>(span);
            column += span;
            for (auto* each : {&own.borderTop, &own.borderBottom, &own.borderStart, &own.borderEnd})
                if (oneIn(random, 5))
                    *each = someBorder(random);
            for (auto* each : {&own.marginTop, &own.marginStart})
                if (oneIn(random, 6))
                    *each = twips(random, 300);
            if (oneIn(random, 5))
                own.shading = someShading(random);
            if (oneIn(random, 5))
                own.verticalAlignment = static_cast<VerticalAlignment>(random() % 3);
            if (oneIn(random, 5))
                own.width = TableWidth{WidthKind::Length, twips(random, 3000) + fromTwips(1)};
            if (oneIn(random, 8))
                own.noWrap = true;
            cell.props = ref(own);
            std::vector<Block> content;
            for (std::size_t left = 1 + random() % 2; left > 0; --left)
                content.push_back(block(someParagraph(random)));
            cell.children = BlockList(content);
            line.cells.push_back(ref(std::move(cell)));
        }
        result.rows.push_back(ref(std::move(line)));
    }
    return result;
}

Document someDocument(Random& random) {
    std::vector<Block> list;
    bool isAfterTable = false;
    for (std::size_t left = random() % 8; left > 0; --left) {
        const bool isTable = !isAfterTable && oneIn(random, 4);
        list.push_back(isTable ? block(someTable(random)) : block(someParagraph(random)));
        isAfterTable = isTable;
    }
    list.push_back(block(someParagraph(random)));
    const Document blank = defaultDocument(PageSize::A4);
    Document result = blank;
    Story body = *blank.stories->body();
    body.blocks = Numberer(1).list(BlockList(list));
    result.stories = ref(StoryMap({ref(std::move(body))}));
    result.numbering = someLists(random);
    StyleSheet sheet = *blank.styles;
    RunProps defaults = someRun(random);
    defaults.hidden.reset();
    overlay(defaults, only(&RunProps::color, Color{}));
    sheet.defaultRun = ref(std::move(defaults));
    const auto addList = [&random](ParagraphProps& props) {
        props.numbering = NumId{random() % 4};
        props.numberingLevel = static_cast<std::uint32_t>(random() % 4);
    };
    ParagraphProps below = someParagraphProps(random);
    if (oneIn(random, 10))
        addList(below);
    sheet.defaultParagraph = ref(std::move(below));
    for (const StyleId& id : {StyleId("Mine"), StyleId("Other"), StyleId("Sign")}) {
        Style style;
        style.id = id;
        style.name = toUtf16(id);
        style.kind = id == "Sign" ? StyleKind::Character : StyleKind::Paragraph;
        style.custom = true;
        style.run = ref(someRun(random));
        if (id != "Sign") {
            style.basedOn = id == "Mine" ? "Normal" : "Mine";
            ParagraphProps props = someParagraphProps(random);
            if (oneIn(random, 3))
                addList(props);
            style.paragraph = ref(std::move(props));
        }
        sheet.styles.push_back(ref(std::move(style)));
    }
    result.styles = ref(std::move(sheet));
    DocSettings settings = *blank.settings;
    settings.defaultTabStop = twips(random, 1000) + fromTwips(1);
    result.settings = ref(settings);
    return result;
}

// ---- What must be the same -------------------------------------------------------------------------------

Border usual(const Border& border) { return border.style == BorderStyle::None ? Border{} : border; }
Shading usual(Shading shade) {
    if (shade.pattern == ShadingPattern::Clear)
        shade.color = {};
    return shade;
}

RunProps comparable(RunProps look) {
    look.shading = usual(valueOf(look.shading));
    if (valueOf(look.underline).style == UnderlineStyle::None)
        look.underline = Underline{UnderlineStyle::None, {}};
    if (look.symbolFont) // RTF has one font for a text, which is that of the sign
        for (auto* each : {&look.fontAscii, &look.fontHighAnsi, &look.fontEastAsia, &look.fontComplex})
            each->reset();
    return look;
}
ParagraphProps comparable(ParagraphProps look) {
    look.shading = usual(valueOf(look.shading));
    for (auto* each :
         {&look.borderTop, &look.borderBottom, &look.borderStart, &look.borderEnd, &look.borderBetween})
        *each = usual(valueOf(*each));
    look.numbering = look.numbering == NumId{} ? NumId{} : NumId{1};
    if (look.numbering == NumId{})
        look.numberingLevel = 0U;
    return look;
}

std::vector<Block> listed(const BlockList& blocks) { return {blocks.begin(), blocks.end()}; }

// With what differs in the message.
void checkEqual(const RunProps& was, const RunProps& is) {
    INFO(RtfLookWriter().characters(was) << " became " << RtfLookWriter().characters(is));
    REQUIRE((was == is));
}
void checkEqual(const ParagraphProps& was, const ParagraphProps& is) {
    INFO(valueOf(was.style) << RtfLookWriter().paragraph(was) << " in " << valueOf(was.numbering).value << '/'
                            << valueOf(was.numberingLevel) << " became " << valueOf(is.style)
                            << RtfLookWriter().paragraph(is) << " in " << valueOf(is.numbering).value << '/'
                            << valueOf(is.numberingLevel));
    REQUIRE((was == is));
}

struct Reader {
    const Document& document;
    StyleResolver resolver = {};
};

void compare(Reader& a, const Paragraph& was, const TablePlace& wasAt, Reader& b, const Paragraph& is,
             const TablePlace& isAt) {
    CAPTURE(toUtf8(was.text));
    REQUIRE(toUtf8(is.text) == toUtf8(was.text));
    checkEqual(comparable(*a.resolver.paragraph(a.document, was.props, wasAt)),
               comparable(*b.resolver.paragraph(b.document, is.props, isAt)));
    const auto lookOfRun = [](Reader& reader, const Paragraph& paragraph, const Ref<RunProps>& props,
                              const TablePlace& at) {
        return comparable(*reader.resolver.run(reader.document, paragraph.props, props, at));
    };
    checkEqual(lookOfRun(a, was, was.mark.props, wasAt), lookOfRun(b, is, is.mark.props, isAt));
    const auto runAt = [](const Paragraph& paragraph, std::uint32_t at) {
        return std::ranges::find_if(paragraph.runs, [at](const Run& run) { return at < run.end; });
    };
    for (std::uint32_t at = 0; at < was.text.size(); ++at) {
        const auto old = runAt(was, at), now = runAt(is, at);
        CAPTURE(at);
        checkEqual(lookOfRun(a, was, old->props, wasAt), lookOfRun(b, is, now->props, isAt));
        const bool wasLink = old->link && !(old->link->url.empty() && old->link->anchor.empty());
        REQUIRE(wasLink == (now->link != nullptr));
        REQUIRE((!wasLink || *old->link == *now->link));
    }
    REQUIRE(was.objects.size() == is.objects.size());
    for (std::size_t i = 0; i < was.objects.size(); ++i) {
        const auto* const image = std::get_if<Ref<Image>>(&was.objects[i]);
        if (image == nullptr) {
            CHECK((was.objects[i] == is.objects[i]));
            continue;
        }
        Image old = **image, now = *std::get<Ref<Image>>(is.objects[i]);
        now.pixelWidth = old.pixelWidth;
        now.pixelHeight = old.pixelHeight;
        CHECK((old == now));
    }
}

void compare(Reader& a, const Table& was, Reader& b, const Table& is) {
    REQUIRE(was.rows.size() == is.rows.size());
    TableProps old = a.resolver.table(a.document, was.props), now = b.resolver.table(b.document, is.props);
    CHECK((old.marginTop == now.marginTop && old.marginBottom == now.marginBottom &&
           old.marginStart == now.marginStart && old.marginEnd == now.marginEnd));
    CHECK((old.alignment == now.alignment && old.rightToLeft == now.rightToLeft));
    CHECK((old.fixedLayout == now.fixedLayout && old.width == now.width));
    for (std::uint32_t row = 0; row < was.rows.size(); ++row) {
        const auto &oldCells = was.rows[row]->cells, &newCells = is.rows[row]->cells;
        REQUIRE(oldCells.size() == newCells.size());
        const RowProps &oldRow = *was.rows[row]->props, &newRow = *is.rows[row]->props;
        CHECK((oldRow.height == newRow.height && oldRow.heightRule == newRow.heightRule));
        CHECK((oldRow.cantSplit == newRow.cantSplit && oldRow.repeatAsHeader == newRow.repeatAsHeader));
        const auto lineBefore = [&](Reader& reader, const Table& table, const TableProps& look,
                                    std::uint32_t column) {
            const auto& cells = table.rows[row]->cells;
            const auto side = [&](std::uint32_t at, bool isStart) {
                return sideDown(
                    look, *cells[at]->props,
                    reader.resolver.cell(reader.document, cells[at]->props, placeOf(table, row, at)), isStart,
                    column == 0);
            };
            return column == 0 ? shownBorder({}, side(0, true))
                               : shownBorder(side(column - 1, false), side(column, true));
        };
        for (std::uint32_t column = 0; column < oldCells.size(); ++column) {
            CAPTURE(row, column);
            // Columns that no cell ends between are one afterwards, and empty ones in front belong to the
            // indent.
            const auto edgesOf = [&](const Table& table, const TableProps& look) {
                const Place place = placesOf(*table.rows[row])[column];
                const ColumnWidths widths(table.grid);
                return std::pair(*look.indent + widths.of(0, place.column),
                                 *look.indent + widths.of(0, place.end()));
            };
            CHECK((edgesOf(was, old) == edgesOf(is, now)));
            const TablePlace wasAt = placeOf(was, row, column), isAt = placeOf(is, row, column);
            const CellProps first = a.resolver.cell(a.document, oldCells[column]->props, wasAt);
            const CellProps second = b.resolver.cell(b.document, newCells[column]->props, isAt);
            CHECK((usual(valueOf(first.shading)) == usual(valueOf(second.shading))));
            CHECK((first.verticalAlignment == second.verticalAlignment && first.noWrap == second.noWrap));
            CHECK((first.marginTop == second.marginTop && first.marginStart == second.marginStart));
            CHECK((oldCells[column]->props->width == newCells[column]->props->width));
            CHECK((lineBefore(a, was, old, column) == lineBefore(b, is, now, column)));
            const std::vector<Block> oldContent = listed(oldCells[column]->children),
                                     newContent = listed(newCells[column]->children);
            REQUIRE(oldContent.size() == newContent.size());
            for (std::size_t i = 0; i < oldContent.size(); ++i)
                compare(a, *std::get<Ref<Paragraph>>(oldContent[i]), wasAt, b,
                        *std::get<Ref<Paragraph>>(newContent[i]), isAt);
        }
    }
}

void checkSame(const Document& was, const Document& is) {
    Reader a{was}, b{is};
    const std::vector<Block> before = listed(was.stories->body()->blocks),
                             after = listed(is.stories->body()->blocks);
    REQUIRE(before.size() == after.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        CAPTURE(i);
        REQUIRE(before[i].index() == after[i].index());
        if (const auto* const paragraph = std::get_if<Ref<Paragraph>>(&before[i]))
            compare(a, **paragraph, {}, b, *std::get<Ref<Paragraph>>(after[i]), {});
        else
            compare(a, *std::get<Ref<Table>>(before[i]), b, *std::get<Ref<Table>>(after[i]));
    }
    const std::vector<ListLabel> labels = computeListLabels(was), read = computeListLabels(is);
    REQUIRE(labels.size() == read.size());
    for (std::size_t i = 0; i < labels.size(); ++i) {
        CHECK(toUtf8(labels[i].text) == toUtf8(read[i].text));
        CHECK((labels[i].suffix == read[i].suffix && labels[i].alignment == read[i].alignment));
    }
    for (const StyleId& id : {StyleId("Mine"), StyleId("Other")}) {
        const auto named = ref(only(&ParagraphProps::style, id));
        CHECK(
            (comparable(*a.resolver.paragraph(was, named)) == comparable(*b.resolver.paragraph(is, named))));
        checkEqual(comparable(*a.resolver.run(was, named, emptyOf<RunProps>())),
                   comparable(*b.resolver.run(is, named, emptyOf<RunProps>())));
    }
    CHECK(was.settings->defaultTabStop == is.settings->defaultTabStop);
    const auto inTwips = [](SectionProps page) {
        for (auto* each :
             {&page.pageWidth, &page.pageHeight, &page.marginTop, &page.marginBottom, &page.marginLeft,
              &page.marginRight, &page.marginHeader, &page.marginFooter, &page.gutter})
            *each = (each->value_or(0) + emuPerTwip / 2) / emuPerTwip;
        return page;
    };
    CHECK((inTwips(*was.finalSection) == inTwips(*is.finalSection)));
}

// The first line that is another one, from both. Empty: there is none.
std::string differenceOf(const std::string& a, const std::string& b) {
    const auto [at, there] = std::ranges::mismatch(a, b);
    if (at == a.end() && there == b.end())
        return "";
    const auto end = static_cast<std::size_t>(at - a.begin());
    const std::size_t start = a.rfind('\n', end) + 1;
    const auto line = [&](const std::string& text) {
        return start <= end ? text.substr(start, text.find('\n', end) - start) : text.substr(end, 100);
    };
    return line(a) + "\n   instead of\n" + line(b);
}

std::string checkFile(const Document& document) {
    REQUIRE(validate(document).empty());
    std::string once = writtenBy(RtfExporter(), document).file;
    CHECK(once == writtenBy(RtfExporter(), document).file);
    CHECK(std::ranges::all_of(once, [](char each) { return each >= ' ' ? each < 0x7F : each == '\n'; }));
    MemorySource source(bytesOf(once));
    const auto check = verifyRtf(document, source, {});
    REQUIRE((check.ok() ? "" : check.error().message) == "");
    return once;
}

void checkLaw(std::uint32_t first, std::uint32_t end) {
    for (std::uint32_t seed = first; seed < end; ++seed) {
        CAPTURE(seed);
        Random random(seed);
        const Document document = someDocument(random);
        const std::string file = checkFile(document);
        const ImportResult read = readRtf(file);
        CHECK(told(read.report) == std::vector<std::string>{});
        checkSame(document, read.document);
        // The first time, the styles of a new document come with it.
        const std::string second = writtenBy(RtfExporter(), read.document).file;
        CHECK(differenceOf(writtenBy(RtfExporter(), readRtf(second).document).file, second) == "");
    }
}

constexpr std::uint32_t count = DE_PROPERTY_SEQUENCES;

} // namespace

TEST_CASE("rtf law: what is written is read as the same") { checkLaw(0, count / 2); }
TEST_CASE("rtf law: what is written is read as the same, more of them") { checkLaw(count / 2, count); }

TEST_CASE("rtf law: documents with everything that a .docx file can have keep their text") {
    for (std::uint32_t seed = 0; seed < count; ++seed) {
        CAPTURE(seed);
        const Document read = readRtf(checkFile(property::startDocumentWithSections(seed))).document;
        const std::string second = writtenBy(RtfExporter(), read).file;
        CHECK(differenceOf(writtenBy(RtfExporter(), readRtf(second).document).file, second) == "");
    }
}
