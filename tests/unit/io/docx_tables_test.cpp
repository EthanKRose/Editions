#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace de;
using namespace de::test;

namespace {

std::string tag(std::string_view name, std::string_view inside) {
    return "<w:" + std::string(name) + ">" + std::string(inside) + "</w:" + std::string(name) + ">";
}
std::string cellOf(std::string_view text, std::string_view props = "") {
    return tag("tc", tag("tcPr", props) + "<w:p><w:r><w:t>" + std::string(text) + "</w:t></w:r></w:p>");
}
std::string gridOf(std::size_t columns) {
    std::string inside;
    for (std::size_t i = 0; i < columns; ++i)
        inside += "<w:gridCol w:w=\"1000\"/>";
    return tag("tblGrid", inside);
}
std::string span(std::size_t columns) { return "<w:gridSpan w:val=\"" + std::to_string(columns) + "\"/>"; }

ImportResult readTable(std::string_view inside) { return read(docx(tag("tbl", inside) + "<w:p/>")); }
const Table& tableOf(const ImportResult& result) { return get<Table>(body(result.document), 0); }
const CellProps& propsAt(const Table& table, std::size_t row, std::size_t cell) {
    return *table.rows.at(row)->cells.at(cell)->props;
}
std::u16string textAt(const Table& table, std::size_t row, std::size_t cell) {
    return get<Paragraph>(table.rows.at(row)->cells.at(cell)->children, 0).text;
}

} // namespace

TEST_CASE("docx: every property of tables, rows and cells is read") {
    const ImportResult result = readTable(
        "<w:tblPr><w:tblStyle w:val=\"Gone\"/><w:tblpPr w:tblpX=\"1\"/><w:bidiVisual/>"
        "<w:tblW w:w=\"5000\" w:type=\"pct\"/><w:jc w:val=\"center\"/><w:tblCellSpacing w:w=\"10\" "
        "w:type=\"dxa\"/>"
        "<w:tblInd w:w=\"-20\" w:type=\"dxa\"/><w:tblBorders><w:top w:val=\"single\"/><w:start "
        "w:val=\"thick\"/>"
        "<w:insideH w:val=\"dotted\"/><w:insideV w:val=\"dashed\"/></w:tblBorders><w:shd w:val=\"solid\"/>"
        "<w:tblLayout w:type=\"fixed\"/><w:tblCellMar><w:left w:w=\"30\" w:type=\"dxa\"/><w:bottom w:w=\"5\" "
        "w:type=\"nil\"/></w:tblCellMar><w:tblLook w:val=\"04A0\"/><w:tblCaption w:val=\"c\"/></w:tblPr>"
        "<w:tblGrid><w:gridCol w:w=\"100\"/><w:gridCol w:w=\"200\"/><w:gridCol/></w:tblGrid>"
        "<w:tr w:rsidR=\"1\"><w:tblPrEx><w:jc w:val=\"left\"/></w:tblPrEx><w:trPr><w:gridBefore w:val=\"1\"/>"
        "<w:wBefore w:w=\"50%\"/><w:cantSplit/><w:trHeight w:val=\"300\"/><w:tblHeader/><w:jc w:val=\"end\"/>"
        "<w:hidden/></w:trPr><w:tc><w:tcPr><w:tcW w:w=\"400\" w:type=\"dxa\"/><w:gridSpan w:val=\"2\"/>"
        "<w:vMerge w:val=\"restart\"/><w:tcBorders><w:end w:val=\"wave\"/><w:tl2br "
        "w:val=\"single\"/></w:tcBorders>"
        "<w:noWrap/><w:tcMar><w:top w:w=\"7\"/></w:tcMar><w:vAlign "
        "w:val=\"bottom\"/></w:tcPr><w:p/></w:tc></w:tr>");
    const Table& table = tableOf(result);
    CHECK(table.grid == std::vector<Emu>{fromTwips(100), fromTwips(200), 0});

    TableProps wanted;
    wanted.style = "Gone";
    wanted.rightToLeft = wanted.fixedLayout = true;
    wanted.width = TableWidth{WidthKind::Percent, 5000};
    wanted.alignment = Alignment::Center;
    wanted.cellSpacing = fromTwips(10);
    wanted.indent = fromTwips(-20);
    wanted.borderTop = Border{BorderStyle::Single, 0, 0, Color{}};
    wanted.borderStart = Border{BorderStyle::Thick, 0, 0, Color{}};
    wanted.borderInsideH = Border{BorderStyle::Dotted, 0, 0, Color{}};
    wanted.borderInsideV = Border{BorderStyle::Dashed, 0, 0, Color{}};
    wanted.shading = Shading{ShadingPattern::Solid, 0, Color{}, Color{}};
    wanted.marginStart = fromTwips(30);
    wanted.marginBottom = Emu{0};
    wanted.look = TableLook{true, false, true, false, true, false};
    wanted.unknown = table.props->unknown;
    CHECK(*table.props == wanted);
    CHECK(keptIn(wanted.unknown) == Lines{"<w:tblpPr w:tblpX=\"1\"/>", "<w:tblCaption w:val=\"c\"/>"});

    RowProps row;
    row.gridBefore = 1U;
    row.widthBefore = TableWidth{WidthKind::Percent, 2500};
    row.cantSplit = row.repeatAsHeader = true;
    row.height = fromTwips(300);
    row.heightRule = HeightRule::AtLeast;
    row.alignment = Alignment::End;
    row.unknown = table.rows.at(0)->props->unknown;
    CHECK(*table.rows[0]->props == row);
    CHECK(keptIn(row.unknown) == Lines{"<w:hidden/>", "<w:tblPrEx><w:jc w:val=\"left\"/></w:tblPrEx>"});

    CellProps cell;
    cell.width = TableWidth{WidthKind::Length, fromTwips(400)};
    cell.gridSpan = 2U;
    cell.verticalMerge = VerticalMerge::Start;
    cell.borderEnd = Border{BorderStyle::Wave, 0, 0, Color{}};
    cell.noWrap = true;
    cell.marginTop = fromTwips(7);
    cell.verticalAlignment = VerticalAlignment::Bottom;
    cell.unknown = propsAt(table, 0, 0).unknown;
    CHECK(propsAt(table, 0, 0) == cell);
    CHECK(keptIn(cell.unknown) == Lines{"<w:tcBorders><w:tl2br w:val=\"single\"/></w:tcBorders>"});
    CHECK(linesOf(result.report) == Lines{"Approximated MissingTarget w:tblStyle Gone",
                                          "Preserved NotShown w:tblpPr", "Preserved NotShown w:hidden",
                                          "Preserved NotShown w:tblPrEx", "Preserved NotShown w:tl2br"});
}

TEST_CASE("docx: the look of a table is read from attributes too, which win") {
    const ImportResult result =
        readTable("<w:tblPr><w:tblLook w:val=\"0000\" w:firstRow=\"1\" w:noHBand=\"1\"/></w:tblPr>" +
                  gridOf(1) + tag("tr", cellOf("a")));
    CHECK(tableOf(result).props->look == TableLook{true, false, false, false, false, true});
}

TEST_CASE("docx: a table that breaks the rules is repaired and says so") {
    const std::string more = "<w:vMerge/>";
    const ImportResult result = readTable(gridOf(1) + tag("tr", cellOf("a") + cellOf("b", more)) +
                                          tag("tr", cellOf("c", span(3))) + tag("tr", ""));
    const Table& table = tableOf(result);
    CHECK(table.grid.size() == 3);
    CHECK(table.rows.size() == 2);
    CHECK(propsAt(table, 0, 1).verticalMerge == VerticalMerge::Start);
    CHECK(textAt(table, 0, 1) == u"b");
    CHECK(linesOf(result.report) == Lines{"Approximated Repaired w:tr", "Approximated Repaired w:tblGrid",
                                          "Approximated Repaired w:vMerge"});

    const ImportResult fine =
        readTable(gridOf(2) + tag("tr", cellOf("a", "<w:vMerge w:val=\"restart\"/>") + cellOf("b")) +
                  tag("tr", cellOf("c", more) + cellOf("d")));
    CHECK(propsAt(tableOf(fine), 1, 0).verticalMerge == VerticalMerge::Continue);
    CHECK(fine.report.items.empty());
}

TEST_CASE("docx: a cell always ends with a paragraph") {
    const std::string inner = tag("tbl", gridOf(1) + tag("tr", cellOf("in")));
    const ImportResult result = readTable(gridOf(2) + tag("tr", tag("tc", "") + tag("tc", inner)));
    const Row& row = *tableOf(result).rows.at(0);
    CHECK(row.cells.at(0)->children.size() == 1);
    CHECK(row.cells.at(1)->children.size() == 2);
    CHECK(textAt(get<Table>(row.cells.at(1)->children, 0), 0, 0) == u"in");
    CHECK(linesOf(result.report) == Lines{"Approximated Repaired w:tc (2)"});
}

TEST_CASE("docx: cells that older files merge with w:hMerge become one") {
    const std::string start = "<w:tcW w:w=\"100\" w:type=\"dxa\"/><w:hMerge w:val=\"restart\"/>";
    const std::string more = "<w:tcW w:w=\"50\" w:type=\"dxa\"/><w:hMerge/>";
    const ImportResult result =
        readTable(gridOf(4) +
                  tag("tr", cellOf("a", start) + tag("tc", tag("tcPr", more) + "<w:p><w:pPr/></w:p>") +
                                cellOf("b", more) + cellOf("c")) +
                  tag("tr", cellOf("d", more) + cellOf("e", span(3))));
    const Table& table = tableOf(result);
    REQUIRE(table.rows.at(0)->cells.size() == 2);
    CHECK(propsAt(table, 0, 0).gridSpan == 3U);
    CHECK(propsAt(table, 0, 0).width == TableWidth{WidthKind::Length, fromTwips(200)});
    const BlockList& merged = table.rows[0]->cells[0]->children;
    REQUIRE(merged.size() == 2); // the text of a cell that was hidden is not lost
    CHECK(get<Paragraph>(merged, 1).text == u"b");
    CHECK(textAt(table, 0, 1) == u"c");
    CHECK(textAt(table, 1, 0) == u"d"); // nothing to go on from
    CHECK(linesOf(result.report) == Lines{"Approximated Repaired w:hMerge (2)"});
}

TEST_CASE("docx: content controls around rows and cells are shared by what is in them") {
    const auto control = [](std::string_view id, std::string_view inside) {
        return tag("sdt", "<w:sdtPr><w:tag w:val=\"" + std::string(id) + "\"/></w:sdtPr>" +
                              tag("sdtContent", inside));
    };
    const std::string row = tag("tr", cellOf("a"));
    const ImportResult result =
        readTable(gridOf(1) + control("out", row + control("in", row)) + control("out", row) +
                  tag("tr", control("cell", cellOf("b"))) + control("none", ""));
    const Table& table = tableOf(result);
    REQUIRE(table.rows.size() == 4);
    REQUIRE(table.rows[0]->shells.size() == 1);
    REQUIRE(table.rows[1]->shells.size() == 2);
    CHECK(table.rows[0]->shells[0] == table.rows[1]->shells[0]);
    CHECK(table.rows[2]->shells.at(0) != table.rows[0]->shells[0]);
    CHECK(table.rows[0]->shells[0]->xml ==
          "<w:sdt><w:sdtPr><w:tag w:val=\"out\"/></w:sdtPr><w:sdtContent/></w:sdt>");
    CHECK(table.rows[1]->shells[1]->xml ==
          "<w:sdt><w:sdtPr><w:tag w:val=\"in\"/></w:sdtPr><w:sdtContent/></w:sdt>");
    CHECK(table.rows[3]->shells.empty());
    CHECK(table.rows[3]->cells.at(0)->shells.size() == 1);
    CHECK(linesOf(result.report) == Lines{"Lost UnknownElement w:sdt"});
}

TEST_CASE("docx: a table without rows is kept as it is") {
    const ImportResult result = readTable(gridOf(1));
    CHECK(get<OpaqueBlock>(body(result.document), 0).xml->xml ==
          "<w:tbl><w:tblGrid><w:gridCol w:w=\"1000\"/></w:tblGrid></w:tbl>");
    CHECK(linesOf(result.report) == Lines{"Preserved UnknownElement w:tbl"});
}

TEST_CASE("docx: markers between rows and cells go to the next paragraph") {
    const ImportResult result = readTable(gridOf(1) + "<w:permStart w:id=\"1\"/>" +
                                          tag("tr", cellOf("a") + "<w:permEnd w:id=\"1\"/>"));
    const Table& table = tableOf(result);
    const Anchor anchor = result.document.anchors->at(0).anchor;
    CHECK(anchor.start == Position{get<Paragraph>(table.rows.at(0)->cells.at(0)->children, 0).id, 0});
    CHECK(anchor.end == Position{paragraphAt(result, 1).id, 0});
}

TEST_CASE("docx: what has no place in a table is reported") {
    const ImportResult result =
        readTable("<x:a/>" + gridOf(1) + "<w:tr x:b=\"1\"><x:c/>" + "<w:tc x:d=\"1\"><w:p/></w:tc></w:tr>");
    CHECK(linesOf(result.report) == Lines{"Lost UnknownElement x:a", "Lost UnknownElement w:tr x:b",
                                          "Lost UnknownElement x:c", "Lost UnknownElement w:tc x:d"});
    CHECK(keptIn(
              tableOf(
                  readTable(
                      "<w:tblGrid><w:gridCol w:w=\"5\" x:e=\"1\"/><w:tblGridChange w:id=\"1\"/></w:tblGrid>" +
                      tag("tr", cellOf("a"))))
                  .props->unknown) ==
          Lines{"<w:tblGrid><w:tblGridChange w:id=\"1\"/></w:tblGrid>", "w:tblGrid/w:gridCol[1 of 1] x:e=1"});
}

TEST_CASE("docx: a content control around a cell that older files hide is reported") {
    const auto cell = [](std::string_view merge) {
        return "<w:tc><w:tcPr><w:hMerge" + std::string(merge) + "/></w:tcPr><w:p/></w:tc>";
    };
    const auto table = [&](const std::string& second) {
        return linesOf(read(docx("<w:tbl><w:tblGrid><w:gridCol/><w:gridCol/><w:gridCol/></w:tblGrid><w:tr>" +
                                 cell(" w:val=\"restart\"") + "<w:sdt><w:sdtContent>" + second +
                                 "</w:sdtContent></w:sdt></w:tr></w:tbl><w:p/>"))
                           .report);
    };
    CHECK(table(cell("")) == Lines{"Lost UnknownElement w:hMerge", "Lost UnknownElement w:sdt"});
    CHECK(table(cell("") + "<w:tc><w:p/></w:tc>") == Lines{"Lost UnknownElement w:hMerge"});
}

TEST_CASE("docx: a cell has its properties once, and what more there is does not become them at a save") {
    const ImportResult result = read(
        docx("<w:tbl><w:tblGrid><w:gridCol/></w:tblGrid><w:tr><w:tc><w:tcPr><w:hMerge w:val=\"restart\"/>"
             "</w:tcPr><w:tcPr><w:vAlign w:val=\"bottom\"/></w:tcPr><w:p/></w:tc></w:tr></w:tbl><w:p/>"));
    const Table& table = tableOf(result);
    CHECK_FALSE(propsAt(table, 0, 0).verticalAlignment);
    CHECK(table.rows.at(0)->cells.at(0)->children.size() == 1);
    CHECK(linesOf(result.report) == Lines{"Approximated Repeated w:tcPr"});
}
