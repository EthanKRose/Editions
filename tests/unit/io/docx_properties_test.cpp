#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace de;
using namespace de::test;

namespace {

ImportResult readRun(std::string_view rPr) {
    return read(docx("<w:p><w:r><w:rPr>" + std::string(rPr) + "</w:rPr><w:t>x</w:t></w:r></w:p>"));
}
RunProps runProps(std::string_view rPr) { return *paragraphAt(readRun(rPr), 0).runs.at(0).props; }
Lines runReport(std::string_view rPr) { return linesOf(readRun(rPr).report); }

ImportResult readLook(std::string_view pPr) {
    return read(docx("<w:p><w:pPr>" + std::string(pPr) + "</w:pPr></w:p>"));
}
ParagraphProps paragraphProps(std::string_view pPr) { return *paragraphAt(readLook(pPr), 0).props; }

} // namespace

TEST_CASE("docx: every run property of the model is read") {
    const RunProps read = runProps(
        R"(<w:rFonts w:ascii="A" w:hAnsi="B" w:eastAsia="C" w:cs="D"/><w:b/><w:bCs w:val="1"/>)"
        R"(<w:i w:val="on"/><w:iCs w:val="0"/><w:caps/><w:smallCaps w:val="false"/><w:strike/>)"
        R"(<w:dstrike w:val="off"/><w:noProof/><w:vanish/><w:color w:val="1F3864"/><w:spacing w:val="-20"/>)"
        R"(<w:w w:val="90"/><w:kern w:val="2"/><w:position w:val="-6"/><w:sz w:val="23"/><w:szCs w:val="12pt"/>)"
        R"(<w:highlight w:val="yellow"/><w:u w:val="dash" w:color="FF0000"/>)"
        R"(<w:shd w:val="pct25" w:color="auto" w:fill="00ff00"/><w:vertAlign w:val="superscript"/><w:rtl/>)"
        R"(<w:lang w:val="en-GB" w:eastAsia="ja-JP" w:bidi="ar-SA"/>)");
    RunProps wanted;
    wanted.fontAscii = u"A";
    wanted.fontHighAnsi = u"B";
    wanted.fontEastAsia = u"C";
    wanted.fontComplex = u"D";
    wanted.bold = wanted.boldComplex = wanted.italic = wanted.caps = wanted.strike = true;
    wanted.noSpellCheck = wanted.hidden = wanted.rightToLeft = true;
    wanted.italicComplex = wanted.smallCaps = wanted.doubleStrike = false;
    wanted.color = Color{false, 0x1F3864};
    wanted.letterSpacing = fromPoints(-1);
    wanted.scalePercent = 90U;
    wanted.kerningFrom = fromPoints(1);
    wanted.raise = fromPoints(-3);
    wanted.size = fromPoints(11.5);
    wanted.sizeComplex = fromPoints(12);
    wanted.highlight = Highlight::Yellow;
    wanted.underline = Underline{UnderlineStyle::Dashed, Color{false, 0xFF0000}};
    wanted.shading = Shading{ShadingPattern::Percent, 25, Color{}, Color{false, 0x00FF00}};
    wanted.verticalPosition = VerticalPosition::Superscript;
    wanted.language = "en-GB";
    wanted.languageEastAsia = "ja-JP";
    wanted.languageComplex = "ar-SA";
    CHECK(read == wanted);
}

TEST_CASE("docx: every paragraph property of the model is read") {
    const ParagraphProps read = paragraphProps(
        R"(<w:keepNext/><w:keepLines/><w:pageBreakBefore/><w:widowControl w:val="0"/>)"
        R"(<w:numPr><w:ilvl w:val="2"/><w:numId w:val="0"/></w:numPr>)"
        R"(<w:pBdr><w:top w:val="single" w:sz="4" w:space="1" w:color="auto"/><w:left w:val="nil"/>)"
        R"(<w:bottom w:val="double" w:sz="6"/><w:right w:val="wave"/><w:between w:val="dotted"/></w:pBdr>)"
        R"(<w:shd w:val="clear" w:fill="EEEEEE"/>)"
        R"(<w:tabs><w:tab w:val="center" w:pos="100"/><w:tab w:val="clear" w:pos="200"/>)"
        R"(<w:tab w:val="right" w:leader="dot" w:pos="300"/></w:tabs><w:bidi/>)"
        R"(<w:spacing w:before="120" w:beforeAutospacing="1" w:after="60" w:line="276" w:lineRule="auto"/>)"
        R"(<w:ind w:left="720" w:right="-10" w:hanging="360"/><w:contextualSpacing/><w:jc w:val="both"/>)"
        R"(<w:outlineLvl w:val="1"/>)");
    ParagraphProps wanted;
    wanted.keepWithNext = wanted.keepLinesTogether = wanted.pageBreakBefore = true;
    wanted.widowControl = false;
    wanted.numberingLevel = 2U;
    wanted.numbering = NumId{};
    wanted.borderTop = Border{BorderStyle::Single, 4, fromPoints(1), Color{}};
    wanted.borderStart = Border{};
    wanted.borderBottom = Border{BorderStyle::Double, 6, 0, Color{}};
    wanted.borderEnd = Border{BorderStyle::Wave, 0, 0, Color{}};
    wanted.borderBetween = Border{BorderStyle::Dotted, 0, 0, Color{}};
    wanted.shading = Shading{ShadingPattern::Clear, 0, Color{}, Color{false, 0xEEEEEE}};
    wanted.tabs = std::vector<TabStop>{{fromTwips(100), TabKind::Center, TabLeader::None},
                                       {fromTwips(200), TabKind::Clear, TabLeader::None},
                                       {fromTwips(300), TabKind::End, TabLeader::Dot}};
    wanted.rightToLeft = wanted.spaceBeforeAuto = wanted.contextualSpacing = true;
    wanted.spaceBefore = fromTwips(120);
    wanted.spaceAfter = fromTwips(60);
    wanted.lineSpacing = LineSpacing{LineSpacingRule::Multiple, 276};
    wanted.indentStart = fromTwips(720);
    wanted.indentEnd = fromTwips(-10);
    wanted.indentFirstLine = fromTwips(-360);
    wanted.alignment = Alignment::Justify;
    wanted.outlineLevel = 1U;
    CHECK(read == wanted);

    const ParagraphProps newer = paragraphProps(R"(<w:spacing w:line="300" w:lineRule="exact"/>)"
                                                R"(<w:ind w:start="10" w:end="1in" w:firstLine="1cm"/>)");
    CHECK(newer.lineSpacing == LineSpacing{LineSpacingRule::Exactly, fromTwips(300)});
    CHECK(newer.indentStart == fromTwips(10));
    CHECK(newer.indentEnd == Emu{914400});
    CHECK(newer.indentFirstLine == Emu{360000});
}

TEST_CASE("docx: properties that the model does not have are kept") {
    CHECK(keptIn(runProps(R"(<w:rFonts w:asciiTheme="none" w:hint="cs"/><w:emboss/><w14:glow w14:rad="5"/>)")
                     .unknown) == Lines{"<w:emboss/>", "<w14:glow w14:rad=\"5\"/>",
                                        "w:rFonts w:asciiTheme=none", "w:rFonts w:hint=cs"});
    const ParagraphProps read = paragraphProps(
        R"(<w:pBdr><w:top w:val="single" w:shadow="1"><x:y/></w:top><w:bar w:val="single"/></w:pBdr>)"
        R"(<w:tabs><w:tab w:val="left" w:pos="1"/><w:tab w:val="left" w:pos="2" x:z="3"/></w:tabs>)"
        R"(<w:textAlignment w:val="top"/><w:numPr><w:ins w:id="1"/></w:numPr>)");
    CHECK(keptIn(read.unknown) ==
          Lines{"<w:pBdr><w:top><x:y/></w:top></w:pBdr>", "<w:pBdr><w:bar w:val=\"single\"/></w:pBdr>",
                "<w:textAlignment w:val=\"top\"/>", "<w:numPr><w:ins w:id=\"1\"/></w:numPr>",
                "w:pBdr/w:top w:shadow=1", "w:tabs/w:tab[2 of 2] x:z=3"});
    REQUIRE(read.unknown.attributes.size() == 2);
    CHECK(read.unknown.attributes[1].namespaceUri == "urn:x");
    CHECK(read.unknown.elements[0].namespaces.size() == 2);
}

TEST_CASE("docx: kept XML has its namespaces when the prefix w means something else") {
    const std::string root =
        R"(<v:document xmlns:v="http://schemas.openxmlformats.org/wordprocessingml/2006/main">)"
        R"(<v:body><v:p><v:pPr><v:pBdr><w:odd xmlns:w="urn:w"/><v:bar/></v:pBdr></v:pPr></v:p></v:body></v:document>)";
    const ImportResult result = read(zipOf(entriesOf(root, {})));
    const UnknownProps& unknown = paragraphAt(result, 0).props->unknown;
    REQUIRE(unknown.elements.size() == 2);
    for (const OpaqueXml& element : unknown.elements) {
        const auto xml = XmlDocument::parseFragment(element.xml, element.namespaces, {});
        REQUIRE(xml.ok());
        CHECK(xml.value().root().is("http://schemas.openxmlformats.org/wordprocessingml/2006/main", "pBdr"));
        CHECK(xml.value().root().firstChild().localName() ==
              (&element == unknown.elements.data() ? "odd" : "bar"));
    }
}

TEST_CASE("docx: a value that the model does not have is shown as the nearest one and kept") {
    const RunProps read = runProps(R"(<w:u w:val="wavyDouble"/>)");
    CHECK(read.underline == Underline{UnderlineStyle::Single, Color{}});
    CHECK(keptIn(read.unknown) == Lines{"w:u w:val=wavyDouble"});
    CHECK(runReport(R"(<w:u w:val="wavyDouble"/>)") ==
          Lines{"Approximated UnsupportedValue w:u val=wavyDouble"});

    const ParagraphProps look =
        paragraphProps(R"(<w:pBdr><w:top w:val="apples" w:sz="20"/></w:pBdr>)"
                       R"(<w:shd w:val="horzStripe" w:fill="111111"/><w:jc w:val="thaiDistribute"/>)");
    CHECK(look.borderTop == Border{BorderStyle::Single, 20, 0, Color{}});
    CHECK(look.shading == Shading{ShadingPattern::Clear, 0, Color{}, Color{false, 0x111111}});
    CHECK(look.alignment == Alignment::Justify);
    CHECK(keptIn(look.unknown).size() == 3);
}

TEST_CASE("docx: values that make no sense are kept, and nothing is set") {
    const RunProps read = runProps(
        R"(<w:b w:val="maybe"/><w:sz w:val="big"/><w:color w:val="12345G"/><w:highlight w:val="pink"/>)"
        R"(<w:szCs w:val="12furlong"/><w:kern w:val=""/><w:w w:val="-"/><w:shd w:val="pct101"/>)");
    RunProps plain;
    plain.shading = Shading{};
    plain.unknown = read.unknown;
    CHECK(read == plain);
    CHECK(read.unknown.attributes.size() == 8);
}

TEST_CASE("docx: a line spacing that is not a multiple although it says so is kept whole") {
    const ImportResult result = readLook("<w:spacing w:line=\"12pt\" w:lineRule=\"auto\"/>");
    CHECK_FALSE(paragraphAt(result, 0).props->lineSpacing.has_value());
    CHECK(keptIn(paragraphAt(result, 0).props->unknown) ==
          Lines{"w:spacing w:line=12pt", "w:spacing w:lineRule=auto"});
}

TEST_CASE("docx: numbers out of range are brought into it and reported, however long they are") {
    const std::string digits(400, '9');
    CHECK(runProps("<w:sz w:val=\"1\"/>").size == fromPoints(1));
    CHECK(runProps("<w:sz w:val=\"3276\"/>").size == fromPoints(1638));
    CHECK(runProps("<w:sz w:val=\"3277\"/>").size == fromPoints(1638));
    CHECK(runProps("<w:sz w:val=\"" + digits + "\"/>").size == fromPoints(1638));
    CHECK(runProps("<w:spacing w:val=\"-" + digits + "\"/>").letterSpacing == -22 * Emu{914400});
    CHECK(runProps("<w:w w:val=\"4294967297\"/>").scalePercent == 600U);
    CHECK(runReport("<w:sz w:val=\"3276\"/>").empty());
    CHECK(runReport("<w:sz w:val=\"3277\"/>") == Lines{"Approximated OutOfRange w:sz val"});

    const ImportResult result =
        readLook("<w:ind w:left=\"31681\" w:right=\"-31680\"/><w:outlineLvl w:val=\"10\"/>"
                 "<w:numPr><w:ilvl w:val=\"9\"/></w:numPr>");
    CHECK(paragraphAt(result, 0).props->indentStart == 22 * Emu{914400});
    CHECK(paragraphAt(result, 0).props->indentEnd == -22 * Emu{914400});
    CHECK(paragraphAt(result, 0).props->outlineLevel == 9U);
    CHECK(paragraphAt(result, 0).props->numberingLevel == 8U);
    CHECK(linesOf(result.report) == Lines{"Approximated OutOfRange w:ind left",
                                          "Approximated OutOfRange w:outlineLvl val",
                                          "Approximated OutOfRange w:ilvl val"});
}

TEST_CASE("docx: decimals count, and are rounded only where the model cannot hold them") {
    CHECK(runProps(R"(<w:sz w:val="21.5"/>)").size == Emu{136525});
    CHECK(runProps(R"(<w:sz w:val=" .5in "/>)").size == Emu{457200});
}

TEST_CASE("docx: of two elements or attributes with one name the first counts") {
    const ImportResult result = readRun(R"(<w:b/><w:b w:val="0"/>)");
    CHECK(paragraphAt(result, 0).runs.at(0).props->bold == true);
    CHECK(linesOf(result.report) == Lines{"Approximated Repeated w:b"});

    const ImportResult twice = read(docx(
        R"(<w:p xmlns:v="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:pPr>)"
        R"(<w:jc w:val="center" v:val="right"/><w:rPr/><w:rPr/></w:pPr><w:pPr/><w:r><w:rPr/><w:rPr/></w:r></w:p>)"));
    CHECK(paragraphAt(twice, 0).props->alignment == Alignment::Center);
    CHECK(linesOf(twice.report) == Lines{"Approximated Repeated v:val", "Approximated Repeated w:rPr (2)",
                                         "Approximated Repeated w:pPr"});
}

TEST_CASE("docx: what is reported is counted each time, although equal properties share an object") {
    const std::string paragraph = R"(<w:p><w:pPr><w:jc w:val="odd"/></w:pPr></w:p>)";
    CHECK(linesOf(read(docx(paragraph + paragraph)).report) ==
          Lines{"Approximated UnsupportedValue w:jc val=odd (2)"});
}
