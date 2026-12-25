#include "core/style/resolver.h"
#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>

using namespace de;
using namespace de::test;

namespace {

ImportResult withStyles(std::string_view inside, std::string_view body = "<w:p/>") {
    return read(docx(body, {styles(inside)}));
}

std::string style(std::string_view id, std::string_view inside, std::string_view type = "paragraph") {
    return "<w:style w:type=\"" + std::string(type) + "\" w:styleId=\"" + std::string(id) + "\">" +
           std::string(inside) + "</w:style>";
}

DocxPart theme(std::string_view fonts) {
    return {"theme", "theme", "word/theme/theme1.xml",
            "application/vnd.openxmlformats-officedocument.theme+xml",
            "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><a:themeElements>"
            "<a:fontScheme name=\"x\">" +
                std::string(fonts) + "</a:fontScheme></a:themeElements></a:theme>"};
}

} // namespace

TEST_CASE("docx: the parts of a style are read") {
    const ImportResult result = withStyles(
        "<w:docDefaults><w:rPrDefault><w:rPr><w:sz w:val=\"22\"/></w:rPr></w:rPrDefault>"
        "<w:pPrDefault><w:pPr><w:spacing w:after=\"160\"/></w:pPr></w:pPrDefault></w:docDefaults>"
        "<w:latentStyles w:count=\"376\"><w:lsdException w:name=\"Normal\"/></w:latentStyles>"
        "<w:style w:type=\"paragraph\" w:default=\"1\" w:customStyle=\"1\" w:styleId=\"N\"><w:name "
        "w:val=\"Normal\"/>"
        "<w:aliases w:val=\"x\"/><w:basedOn w:val=\"B\"/><w:next w:val=\"C\"/><w:link w:val=\"L\"/>"
        "<w:uiPriority w:val=\"99\"/><w:semiHidden/><w:unhideWhenUsed/><w:qFormat/><w:rsid w:val=\"00AA\"/>"
        "<w:pPr><w:keepNext/></w:pPr><w:rPr><w:b/></w:rPr></w:style>" +
        style("B", "") + style("C", "", "character"));
    const StyleSheet& sheet = *result.document.styles;
    CHECK(sheet.defaultRun->size == fromPoints(11));
    CHECK(sheet.defaultParagraph->spaceAfter == fromTwips(160));
    REQUIRE(sheet.unknown.elements.size() == 1);
    CHECK(sheet.unknown.elements[0].xml.starts_with("<w:latentStyles w:count=\"376\">"));
    REQUIRE(sheet.styles.size() == 3);

    Style wanted;
    wanted.id = "N";
    wanted.name = u"Normal";
    wanted.basedOn = "B";
    wanted.next = "C";
    wanted.link = "L";
    wanted.isDefault = wanted.custom = wanted.hidden = wanted.quickStyle = true;
    wanted.priority = 99;
    wanted.paragraph = ref(only(&ParagraphProps::keepWithNext, true));
    wanted.run = ref(bold());
    wanted.unknown = sheet.styles[0]->unknown;
    CHECK(*sheet.styles[0] == wanted);
    CHECK(keptIn(wanted.unknown) == Lines{"<w:aliases w:val=\"x\"/>", "<w:unhideWhenUsed/>"});
    CHECK(sheet.styles[2]->kind == StyleKind::Character);
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: a table style has properties for the parts of a table") {
    const ImportResult result = withStyles(
        style("T",
              "<w:tblPr><w:tblStyleRowBandSize w:val=\"2\"/></w:tblPr><w:trPr><w:cantSplit/></w:trPr>"
              "<w:tcPr><w:noWrap/></w:tcPr><w:tblStylePr w:type=\"firstRow\"><w:pPr><w:keepNext/></w:pPr>"
              "<w:rPr><w:b/></w:rPr><w:tblPr/><w:trPr><w:tblHeader/></w:trPr><w:tcPr><w:noWrap/></w:tcPr>"
              "</w:tblStylePr><w:tblStylePr w:type=\"band2Horz\"><w:x/></w:tblStylePr>"
              "<w:tblStylePr w:type=\"odd\"/>",
              "table"));
    const Style& read = *result.document.styles->styles.at(0);
    CHECK(read.table->rowBandSize == 2U);
    CHECK(read.row->cantSplit == true);
    CHECK(read.cell->noWrap == true);
    REQUIRE(read.parts.size() == 2);
    CHECK(read.parts[0].part == TablePart::FirstRow);
    CHECK(read.parts[0].paragraph->keepWithNext == true);
    CHECK(read.parts[0].run->bold == true);
    CHECK(read.parts[0].row->repeatAsHeader == true);
    CHECK(read.parts[0].cell->noWrap == true);
    CHECK(read.parts[1].part == TablePart::EvenRows);
    CHECK(keptIn(read.parts[1].unknown) == Lines{"<w:x/>"});
    CHECK(keptIn(read.unknown) == Lines{"<w:tblStylePr w:type=\"odd\"/>"});
}

TEST_CASE("docx: a name of a style that does not exist is kept and reported") {
    const std::string body =
        "<w:p><w:pPr><w:pStyle w:val=\"Gone\"/></w:pPr><w:r><w:rPr><w:rStyle w:val=\"P\"/>"
        "</w:rPr><w:t>x</w:t></w:r></w:p><w:p><w:pPr><w:pStyle w:val=\"P\"/></w:pPr></w:p>";
    const ImportResult result = withStyles(style("P", ""), body);
    CHECK(paragraphAt(result, 0).props->style == "Gone");
    CHECK(paragraphAt(result, 0).runs.at(0).props->style == "P"); // which is no character style
    CHECK(linesOf(result.report) ==
          Lines{"Approximated MissingTarget w:pStyle Gone", "Approximated MissingTarget w:rStyle P"});
}

TEST_CASE("docx: of two styles with one ID the first is kept, and one without an ID is not") {
    const ImportResult result = withStyles(style("A", "<w:name w:val=\"one\"/>") +
                                           style("A", "<w:name w:val=\"two\"/>") + "<w:style/>");
    REQUIRE(result.document.styles->styles.size() == 1);
    CHECK(result.document.styles->styles[0]->name == u"one");
    CHECK(linesOf(result.report) == Lines{"Approximated Repeated w:style A", "Lost UnknownElement w:style"});
}

TEST_CASE("docx: circles of styles that are based on one another are cut") {
    const auto based = [](std::string_view id, std::string_view on) {
        return style(id, "<w:basedOn w:val=\"" + std::string(on) + "\"/>");
    };
    const ImportResult result =
        withStyles(based("A", "B") + based("B", "C") + based("C", "A") + based("S", "S") + based("D", "A"));
    std::size_t cut = 0;
    for (const Ref<Style>& each : result.document.styles->styles) {
        std::size_t steps = 0;
        for (Ref<Style> at = each; at && at->basedOn && steps < 10; ++steps)
            at = result.document.styles->find(*at->basedOn);
        CHECK(steps < 10);
        cut += each->basedOn ? 0U : 1U;
    }
    CHECK(cut == 2);
    CHECK(result.document.styles->find("D")->basedOn == "A");
    CHECK(linesOf(result.report) ==
          Lines{"Approximated Repaired w:basedOn A", "Approximated Repaired w:basedOn S"});
}

TEST_CASE("docx: a chain of styles beyond the limit is kept and reported") {
    const auto chainOf = [](std::size_t length) {
        std::string all;
        for (std::size_t i = 0; i < length; ++i)
            all += style("S" + std::to_string(i),
                         i == 0 ? "" : "<w:basedOn w:val=\"S" + std::to_string(i - 1) + "\"/>");
        return withStyles(all);
    };
    CHECK(chainOf(64).report.items.empty());
    const ImportResult longer = chainOf(66);
    CHECK(longer.document.styles->styles.back()->basedOn == "S64");
    CHECK(linesOf(longer.report) == Lines{"Approximated OutOfRange w:basedOn (2)"});
    // 20,000 in a row must not take time by the square of their number.
    CHECK(chainOf(20'000).document.styles->styles.size() == 20'000);
}

TEST_CASE("docx: fonts of the theme are resolved and stay named") {
    const std::string look =
        "<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:asciiTheme=\"minorHAnsi\" w:ascii=\"Old\" "
        "w:hAnsiTheme=\"majorHAnsi\" w:eastAsiaTheme=\"minorEastAsia\" w:eastAsia=\"Mincho\" "
        "w:cstheme=\"minorBidi\"/></w:rPr></w:rPrDefault></w:docDefaults>";
    const ImportResult result = read(
        docx("<w:p/>",
             {styles(look),
              theme("<a:majorFont><a:latin typeface=\"Big\"/></a:majorFont><a:minorFont><a:latin "
                    "typeface=\"Small\"/><a:ea typeface=\"\"/><a:cs typeface=\"Arabic\"/></a:minorFont>")}));
    const RunProps& read = *result.document.styles->defaultRun;
    CHECK(read.fontAscii == u"Small");
    CHECK(read.fontHighAnsi == u"Big");
    CHECK(read.fontEastAsia == u"Mincho"); // the theme has none
    CHECK(read.fontComplex == u"Arabic");
    CHECK(keptIn(read.unknown) ==
          Lines{"w:rFonts w:asciiTheme=minorHAnsi", "w:rFonts w:hAnsiTheme=majorHAnsi",
                "w:rFonts w:eastAsiaTheme=minorEastAsia", "w:rFonts w:cstheme=minorBidi"});
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: a font of the theme for other scripts depends on the languages in the settings") {
    const auto fonts = [](std::string_view languages) {
        const std::string body = "<w:p><w:r><w:rPr><w:rFonts w:eastAsiaTheme=\"minorEastAsia\" "
                                 "w:cstheme=\"minorBidi\"/></w:rPr><w:t>a</w:t></w:r></w:p>";
        const DocxPart part =
            theme("<a:minorFont><a:latin typeface=\"L\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/>"
                  "<a:font script=\"Jpan\" typeface=\"Yu Mincho\"/><a:font script=\"Hant\" "
                  "typeface=\"PMingLiU\"/><a:font script=\"Hans\" typeface=\"SimSun\"/>"
                  "<a:font script=\"Hebr\" typeface=\"Arial\"/></a:minorFont>");
        const ImportResult result =
            read(docx(body, {part, settings("<w:themeFontLang " + std::string(languages) + "/>")}));
        const RunProps& props = *paragraphAt(result, 0).runs.at(0).props;
        return props.fontEastAsia.value_or(u"-") + u"/" + props.fontComplex.value_or(u"-");
    };
    CHECK(fonts("w:eastAsia=\"ja-JP\" w:bidi=\"he-IL\"") == u"Yu Mincho/Arial");
    CHECK(fonts("w:eastAsia=\"zh-TW\" w:bidi=\"th-TH\"") == u"PMingLiU/-"); // the theme has none for Thai
    CHECK(fonts("w:eastAsia=\"zh-CN\"") == u"SimSun/-");
    CHECK(fonts("w:val=\"en-US\"") == u"-/-");
}
