#include "core/style/resolver.h"

#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace de;
using namespace de::test;

namespace {

// Each part sets the paragraph's indentStart to its own number, counted from 1.
TablePartStyle part(TablePart which) {
    const auto number = static_cast<Emu>(which) + 1;
    TablePartStyle result;
    result.part = which;
    result.paragraph = ref(only(&ParagraphProps::indentStart, number));
    result.row = ref(only(&RowProps::height, number));
    result.cell = ref(only(&CellProps::marginTop, number));
    return result;
}

Document with(const std::vector<Style>& styles) {
    StyleSheet sheet;
    for (const Style& each : styles)
        sheet.styles.push_back(ref(each));
    Document d = doc(p());
    d.styles = ref(std::move(sheet));
    return d;
}

Style tableStyle(StyleId id, const std::vector<TablePart>& parts, std::optional<StyleId> basedOn = {}) {
    Style s;
    s.id = std::move(id);
    s.kind = StyleKind::Table;
    s.basedOn = std::move(basedOn);
    for (const TablePart each : parts)
        s.parts.push_back(part(each));
    return s;
}

std::vector<TablePart> allParts() {
    std::vector<TablePart> result;
    result.reserve(13);
    for (int i = 12; i >= 0; --i) // file order is not precedence
        result.push_back(static_cast<TablePart>(i));
    return result;
}

TablePlace at(std::uint32_t row, std::uint32_t column, TableLook look, std::uint32_t band = 1) {
    TableProps props = only(&TableProps::style, "T");
    props.look = look;
    props.rowBandSize = band;
    props.columnBandSize = band;
    return {ref(props), row, 5, column, 5};
}

Emu number(TablePart which) { return static_cast<Emu>(which) + 1; }

} // namespace

TEST_CASE("the conditional parts of a table style, the later winning over the earlier") {
    using enum TablePart;
    const TableLook all{true, true, true, true, true, true};
    const TableLook rowBands{false, false, false, false, true, false};
    const TableLook columnBands{false, false, false, false, false, true};
    const TableLook none{};
    struct Case {
        std::uint32_t row = 0, column = 0;
        TableLook look;
        std::uint32_t band = 0;
        TablePart expected{};
    };
    const Case cases[] = {
        {2, 2, none, 1, WholeTable},
        {0, 2, rowBands, 1, OddRows}, // no first row: banding starts at the top
        {1, 2, rowBands, 1, EvenRows},
        {1, 2, rowBands, 2, OddRows},
        {2, 2, rowBands, 2, EvenRows},
        {2, 0, columnBands, 1, OddColumns},
        {2, 1, columnBands, 0, EvenColumns}, // a band size of 0 counts as 1
        {1, 1, all, 1, OddRows},             // rows over columns; banding starts after the first row
        {2, 1, all, 1, EvenRows},
        {1, 0, all, 1, FirstColumn},
        {1, 4, all, 1, LastColumn},
        {0, 2, all, 1, FirstRow},
        {4, 2, all, 1, LastRow},
        {0, 0, all, 1, TopLeftCell},
        {0, 4, all, 1, TopRightCell},
        {4, 0, all, 1, BottomLeftCell},
        {4, 4, all, 1, BottomRightCell},
        {0, 0, {true, false, false, false, false, false}, 1, FirstRow}, // a corner needs both
    };
    const Document d = with({tableStyle("T", allParts())});
    StyleResolver resolver;
    int index = 0;
    for (const Case& c : cases) {
        INFO("case " << index++);
        const TablePlace place = at(c.row, c.column, c.look, c.band);
        CHECK(resolver.paragraph(d, ref(ParagraphProps{}), place)->indentStart == number(c.expected));
        CHECK(resolver.row(d, ref(RowProps{}), place).height == number(c.expected));
        CHECK(resolver.cell(d, ref(CellProps{}), place).marginTop == number(c.expected));
    }
}

TEST_CASE("a later part wins even from a parent style, and direct properties win over all") {
    const Document d =
        with({tableStyle("Base", {TablePart::FirstRow}), tableStyle("T", {TablePart::WholeTable}, "Base")});
    const TablePlace place = at(0, 0, {true, false, false, false, false, false});
    StyleResolver resolver;
    CHECK(resolver.row(d, ref(RowProps{}), place).height == number(TablePart::FirstRow));
    CHECK(resolver.row(d, ref(only(&RowProps::height, 99)), place).height == 99);
}

TEST_CASE("effective table, row and cell properties") {
    Style s = tableStyle("T", {});
    TableProps fromStyle = only(&TableProps::look, TableLook{true, false, false, false, false, false});
    fromStyle.marginStart = 5;
    fromStyle.shading = Shading{ShadingPattern::Solid, 0, {}, {}};
    s.table = ref(fromStyle);
    s.parts.push_back(part(TablePart::FirstRow));
    const Document d = with({s});
    StyleResolver resolver;

    TableProps direct = only(&TableProps::style, "T");
    direct.marginEnd = 6;
    const TableProps table = resolver.table(d, ref(direct));
    CHECK(table.marginStart == 5);
    CHECK(table.marginEnd == 6);
    CHECK(table.marginTop == 0);
    CHECK(table.rowBandSize == 1u);
    CHECK((table.width && table.alignment && table.indent && table.fixedLayout && table.cellSpacing));
    CHECK((table.borderTop && table.borderBottom && table.borderStart && table.borderEnd));
    CHECK((table.borderInsideH && table.borderInsideV && table.columnBandSize && table.rightToLeft));
    CHECK(resolver.table(d, ref(TableProps{})).marginStart == fromTwips(108));

    // The look comes from the style when the table has none.
    const TablePlace place{ref(direct), 0, 2, 0, 2};
    const CellProps cell = resolver.cell(d, ref(CellProps{}), place);
    CHECK(cell.marginTop == number(TablePart::FirstRow));
    CHECK(cell.marginStart == 5);
    CHECK(cell.marginEnd == 6);
    CHECK(cell.shading == fromStyle.shading);
    CHECK((cell.gridSpan && cell.width && cell.marginBottom && cell.verticalAlignment && cell.noWrap));
    CHECK_FALSE(cell.verticalMerge);
    CHECK_FALSE(cell.borderTop);

    const RowProps row = resolver.row(d, ref(RowProps{}), place);
    CHECK((row.gridBefore && row.gridAfter && row.widthBefore && row.widthAfter && row.height));
    CHECK((row.heightRule && row.cantSplit && row.repeatAsHeader && row.alignment));
}
