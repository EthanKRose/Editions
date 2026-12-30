#include "core/derived/list_labels.h"
#include "support/rtf.h"

#include <cstdint>
#include <string>
#include <vector>

using namespace de;
using namespace de::test;

using Words = std::vector<std::string>;

TEST_CASE("rtf reader: paragraphs, breaks and special characters") {
    CHECK(shown(readRtf(rtf(R"(one\par two\par)")).document) == "one\ntwo\n");
    CHECK(shown(readRtf(rtf(R"(one\par two)")).document) == "one\ntwo\n");
    CHECK(shown(readRtf(rtf("one\\\ntwo\\\r\nthree\n and\r\n more")).document) ==
          "one\ntwo\nthree and more\n");
    CHECK(shown(readRtf(rtf(R"(a\tab b\line c\~d\_e\-f\emdash g\{\}\\)")).document) ==
          "a\tb\nc\u00A0d\u2011e\u00ADf\u2014g{}\\\n");
    CHECK(shown(readRtf(rtf("")).document) == "\n");
    CHECK(shown(readRtf(rtf(R"(\par\par)")).document) == "\n\n");
    const Document page = readRtf(rtf(R"(a\page b\column c)")).document;
    REQUIRE(paragraphAt(page, 0)->objects.size() == 2);
    CHECK(std::get<Ref<Break>>(paragraphAt(page, 0)->objects[0])->kind == BreakKind::Page);
    CHECK(std::get<Ref<Break>>(paragraphAt(page, 0)->objects[1])->kind == BreakKind::Column);
}

TEST_CASE("rtf reader: code pages") {
    CHECK(shown(readRtf(rtf(R"(caf\'e9 \'80)")).document) == "caf\u00E9 \u20AC\n");
    const std::string fonts =
        R"({\rtf1\ansi\ansicpg1251\deff0{\fonttbl{\f0 A;}{\f1\fcharset161 B;}{\f2\fcharset2 Symbol;}{\f3\fcharset128 C;}})";
    CHECK(shown(readRtf(fonts + R"(\'cf\f1\'e1\f2\'b7})").document) == "\u041F\u03B1\uF0B7\n");
    // Characters of two bytes, of which the second may look like a letter or a brace.
    const ImportResult east = readRtf(fonts + R"(\f3 a\'82\'a0b\'83Ac\'83\'7dd})");
    CHECK(shown(east.document) == "a\uFFFDb\uFFFDc\uFFFDd\n");
    REQUIRE(east.report.items.size() == 1);
    CHECK(east.report.items[0].code == LossCode::Encoding);
    CHECK(east.report.items[0].count == 3);
    CHECK(east.report.hasLoss());
}

TEST_CASE("rtf reader: characters of Unicode and what stands for them") {
    CHECK(shown(readRtf(rtf(R"(\u8211?-\u20013\'3f\uc0\u8364 x\uc2\u233 ab c)")).document) ==
          "\u2013-\u4E2D\u20ACx\u00E9 c\n");
    // Pairs, also as negative numbers, and halves of them.
    CHECK(shown(readRtf(rtf(R"(\uc0\u-10179 \u-8704 \u55357 \u56832 \u55357 x)")).document) ==
          "\U0001F600\U0001F600\uFFFDx\n");
    // One pair with two looks stays whole.
    CHECK(shown(readRtf(rtf(R"(\uc0\u55357{\b\u56832 b})")).document) == "\U0001F600b\n");
    // The count belongs to the group, whose end also ends what stands for a character.
    CHECK(shown(readRtf(rtf(R"({\uc3\u233 a}bcd\u233 ef)")).document) == "\u00E9bcd\u00E9f\n");
    CHECK(shown(readRtf(rtf(R"(\u233\par x)")).document) == "\u00E9\nx\n");
    CHECK(shown(readRtf(rtf(R"(\u65532?\u65535?\u1?x)")).document) == "\uFFFD\uFFFD\uFFFDx\n");
}

TEST_CASE("rtf reader: looks of characters, which groups end") {
    const Document document = readRtf(rtf(R"(a{\b\i\f1\fs36\cf1 b{\b0 c}}d)")).document;
    REQUIRE(shown(document) == "abcd\n");
    CHECK(lookAt(document, 0, 0).bold == false);
    const RunProps b = lookAt(document, 0, 1);
    CHECK((b.bold == true && b.boldComplex == true && b.italic == true));
    CHECK((b.fontAscii == u"Georgia" && b.fontHighAnsi == u"Georgia" && b.fontEastAsia == u"Georgia" &&
           b.fontComplex == u"Georgia"));
    CHECK((b.size == fromPoints(18) && b.sizeComplex == fromPoints(18)));
    CHECK(b.color == Color{false, 0xFF0000});
    CHECK((lookAt(document, 0, 2).bold == false && lookAt(document, 0, 2).italic == true));
    CHECK(lookAt(document, 0, 3) == lookAt(document, 0, 0));
    CHECK((lookAt(document, 0, 3).size == fromPoints(12) && lookAt(document, 0, 3).fontAscii == u"Arial"));

    const auto look = [](std::string_view words) {
        return lookAt(readRtf(rtf(std::string(words) + " x")).document, 0, 0);
    };
    CHECK(look("\\ulwave\\ulc2").underline == Underline{UnderlineStyle::Wave, {false, 0x0000FF}});
    CHECK(valueOf(look("\\ul\\ulnone").underline).style == UnderlineStyle::None);
    CHECK(valueOf(look("\\ul\\ul0").underline).style == UnderlineStyle::None);
    CHECK((look("\\strike").strike == true && look("\\striked1").doubleStrike == true &&
           look("\\caps").caps == true && look("\\scaps").smallCaps == true && look("\\v").hidden == true &&
           look("\\noproof").noSpellCheck == true));
    CHECK(look("\\super").verticalPosition == VerticalPosition::Superscript);
    CHECK(look("\\super\\nosupersub").verticalPosition == VerticalPosition::Baseline);
    CHECK((look("\\up6").raise == fromPoints(3) && look("\\dn4").raise == fromPoints(-2)));
    CHECK(look("\\expnd8\\expndtw40").letterSpacing == fromTwips(40));
    CHECK((look("\\kerning28").kerningFrom == fromPoints(14) && look("\\charscalex80").scalePercent == 80U));
    CHECK(look("\\highlight3").highlight == Highlight::Yellow);
    CHECK(valueOf(look("\\highlight4").shading).fill == Color{false, 0x010203});
    CHECK(valueOf(look("\\cb2").shading).fill == Color{false, 0x0000FF});
    CHECK((look("\\lang1031").language == "de-DE" && look("\\langfe2052").languageEastAsia == "zh-CN"));
    CHECK(look("\\b\\plain") == look("\\b0"));
    CHECK(look("\\cf99") == look(""));
}

TEST_CASE("rtf reader: fonts and looks of other scripts") {
    // As Word writes them.
    const Document document =
        readRtf(rtf(R"(\plain\rtlch\fcs1\af1\afs40\ab\ltrch\fcs0\f0\fs20\loch\af1\hich\af0\dbch\af1 x)"
                    R"({\ltrch\fcs1\af0\rtlch\fcs0\f1\b\lang1037 y})"))
            .document;
    const RunProps x = lookAt(document, 0, 0);
    CHECK((x.fontAscii == u"Georgia" && x.fontHighAnsi == u"Arial" && x.fontEastAsia == u"Georgia"));
    CHECK((x.fontComplex == u"Georgia" && x.sizeComplex == fromPoints(20) && x.size == fromPoints(10)));
    CHECK((x.boldComplex == true && x.bold == false && x.rightToLeft == false));
    const RunProps y = lookAt(document, 0, 1);
    CHECK((y.rightToLeft == true && y.boldComplex == true && y.fontComplex == u"Georgia"));
}

TEST_CASE("rtf reader: formatting of paragraphs, until the next \\pard") {
    const Document document =
        readRtf(rtf(R"(\qc\li720\ri360\fi-360\sb120\sa240\sl360\slmult1\keepn\keep\pagebb a\par b\par)"
                    R"(\pard\qj\sl-280\nowidctlpar\contextualspace\outlinelevel1 c\par\pard\sl300 d)"))
            .document;
    const ParagraphProps a = lookOf(document, 0);
    CHECK(a.alignment == Alignment::Center);
    CHECK((a.indentStart == fromTwips(720) && a.indentEnd == fromTwips(360) &&
           a.indentFirstLine == fromTwips(-360)));
    CHECK((a.spaceBefore == fromPoints(6) && a.spaceAfter == fromPoints(12)));
    CHECK(a.lineSpacing == LineSpacing{LineSpacingRule::Multiple, 360});
    CHECK((a.keepWithNext == true && a.keepLinesTogether == true && a.pageBreakBefore == true));
    CHECK(lookOf(document, 1) == a);
    const ParagraphProps c = lookOf(document, 2);
    CHECK((c.alignment == Alignment::Justify && c.indentStart == 0 && c.keepWithNext == false));
    CHECK(c.lineSpacing == LineSpacing{LineSpacingRule::Exactly, fromPoints(14)});
    CHECK((c.widowControl == false && c.contextualSpacing == true && c.outlineLevel == 1U));
    CHECK(lookOf(document, 3).lineSpacing == LineSpacing{LineSpacingRule::AtLeast, fromPoints(15)});

    const auto look = [](std::string_view words) {
        return lookOf(readRtf(rtf(std::string(words) + " x\\par")).document, 0);
    };
    CHECK(valueOf(look("\\tqr\\tldot\\tx1440\\tx720\\tb900").tabs) ==
          std::vector<TabStop>{{fromTwips(720), TabKind::Start, TabLeader::None},
                               {fromTwips(900), TabKind::Bar, TabLeader::None},
                               {fromTwips(1440), TabKind::End, TabLeader::Dot}});
    CHECK(valueOf(look("\\cbpat3").shading).fill == Color{false, 0xFFFF00});
    CHECK(look("\\cbpat3\\cfpat1\\shading2500").shading ==
          Shading{ShadingPattern::Percent, 25, {false, 0xFF0000}, {false, 0xFFFF00}});
    const ParagraphProps border = look("\\brdrb\\brdrdb\\brdrw20\\brsp40\\brdrcf1");
    CHECK(border.borderBottom == Border{BorderStyle::Double, 8, fromPoints(2), {false, 0xFF0000}});
    CHECK(border.borderTop == Border{});
    const ParagraphProps box = look("\\box\\brdrs\\brdrw10");
    CHECK((box.borderTop && box.borderTop == box.borderEnd && valueOf(box.borderStart).eighthPoints == 4U));
    // Left is where a paragraph from right to left ends.
    const ParagraphProps right = look("\\rtlpar\\qr\\li720");
    CHECK((right.rightToLeft == true && right.alignment == Alignment::Start &&
           right.indentEnd == fromTwips(720)));
}

TEST_CASE("rtf reader: styles") {
    const std::string sheet =
        R"({\stylesheet{\sa100\fs22\snext0 Normal;}{\s1\sbasedon0\snext0\sqformat\spriority9\sa100\keepn\b\fs32 heading 1;})"
        R"({\s2\sbasedon1\sa100\keepn\b\i\fs32\slink11 My own;}{\*\cs10\additive Default Paragraph Font;})"
        R"({\*\cs11\additive\sbasedon10\cf1\ul Mine;}{\*\ts12 Some Table;}})";
    const Document document =
        readRtf(
            rtf(R"(\pard\plain\s1\sa100\keepn\b\fs32 one{\b0 not}\par\pard\plain\s2\sa100\keepn\qc\b\i\fs32 two\par)"
                R"(\pard\plain\sa100\fs22 three{\cs11\cf1\ul four}\par)",
                sheet))
            .document;
    const Style heading = *document.styles->find("Heading1");
    CHECK((heading.name == u"heading 1" && heading.basedOn == "Normal" && heading.priority == 9));
    CHECK(
        (heading.paragraph->keepWithNext == true && !heading.paragraph->spaceAfter)); // that is as in Normal
    CHECK((heading.run->bold == true && heading.run->size == fromPoints(16)));
    const Style own = *document.styles->find("Myown");
    CHECK((own.name == u"My own" && own.basedOn == "Heading1" && own.custom && own.link == "Mine"));
    CHECK(*own.run == [] {
        RunProps italic;
        italic.italic = italic.italicComplex = true;
        return italic;
    }());
    CHECK(document.styles->find("Normal")->isDefault);
    CHECK(document.styles->find("Normal")->paragraph->spaceAfter == fromPoints(5));

    // Only what differs from the style is formatting of the text.
    CHECK(paragraphAt(document, 0)->props->style == "Heading1");
    CHECK(*paragraphAt(document, 0)->runs[0].props == RunProps{});
    CHECK(paragraphAt(document, 0)->runs[1].props->bold == false);
    CHECK(*paragraphAt(document, 1)->props == [] {
        ParagraphProps centered;
        centered.style = "Myown";
        centered.alignment = Alignment::Center;
        return centered;
    }());
    CHECK(*paragraphAt(document, 2)->props == ParagraphProps{});
    CHECK(*paragraphAt(document, 2)->runs[1].props == only(&RunProps::style, "Mine"));
    CHECK(document.styles->find("Heading2") != nullptr); // to choose, though the file has none
}

TEST_CASE("rtf reader: files that leave out what a style says") {
    const std::string sheet =
        R"({\stylesheet{\s0\snext0\f1\fs24 Normal;}{\s29\sbasedon0\snext28\sb240\keepn\f0\fs28 Heading;})"
        R"({\s1\sbasedon29\fs48\b heading 1;}}{\*\generator LibreOffice/24.2})";
    const Document document = readRtf(rtf(R"(\pard\plain\s1\b\fs48 one\par)", sheet)).document;
    CHECK((lookOf(document, 0).keepWithNext == true && lookOf(document, 0).spaceBefore == fromPoints(12)));
    const RunProps look = lookAt(document, 0, 0);
    CHECK((look.fontAscii == u"Arial" && look.size == fromPoints(24) && look.bold == true));
}

TEST_CASE("rtf reader: lists") {
    const std::string tables =
        R"({\*\listtable{\list\listtemplateid1{\listlevel\levelnfc0\levelstartat3\levelfollow0{\leveltext\leveltemplateid1\'02\'00.;}{\levelnumbers\'01;}\fi-360\li720}{\listlevel\levelnfc4\levelfollow1{\leveltext\'04\'00.\'01);}{\levelnumbers\'01\'03;}\fi-360\li1440}{\listname ;}\listid7})"
        R"({\list{\listlevel\levelnfc23{\leveltext\'01\u8226 ?;}{\levelnumbers;}\f2\cf1\li360}\listid8}})"
        R"({\*\listoverridetable{\listoverride\listid7\listoverridecount0\ls1}{\listoverride\listid7\listoverridecount1{\lfolevel\listoverridestartat\levelstartat9}\ls2}{\listoverride\listid8\listoverridecount0\ls5}})";
    const Document document =
        readRtf(
            rtf(R"(\pard{\listtext 3.\tab}\ls1\ilvl0\fi-360\li720 a\par{\listtext\tab}b\par\pard\ls1\ilvl1\fi-360\li1440 c\par)"
                R"(\pard\ls2 d\par\pard\ls5\li360 e\par\pard f\par\ls77 g)",
                tables))
            .document;
    CHECK(shown(document) == "a\nb\nc\nd\ne\nf\ng\n");
    const std::vector<ListLabel> labels = computeListLabels(document);
    REQUIRE(labels.size() == 5);
    CHECK((labels[0].text == u"3." && labels[1].text == u"4." && labels[2].text == u"4.a)" &&
           labels[3].text == u"9." && labels[4].text == u"\u2022"));
    CHECK(labels[2].suffix == LabelSuffix::Space);
    // The indents are those of the level.
    CHECK(
        (!paragraphAt(document, 0)->props->indentStart && lookOf(document, 0).indentStart == fromTwips(720)));
    CHECK(lookOf(document, 3).indentStart == 0);
    const NumberingLevel& bullet = document.numbering->abstracts[1].levels[0];
    CHECK((bullet.run->fontAscii == u"Symbol" && bullet.run->color == Color{false, 0xFF0000}));
}

TEST_CASE("rtf reader: an indent that is also that of a list stays without the list") {
    const std::string tables =
        R"({\stylesheet{\s0 Normal;}{\s1\ls1\li360 In list;}{\s2\sbasedon1\li360 Out of it;}})"
        R"({\*\listtable{\list{\listlevel\levelnfc0\li360}\listid7}{\list{\listlevel\levelnfc0}\listid8}})"
        R"({\*\listoverridetable{\listoverride\listid7\ls1}{\listoverride\listid8\ls2}})";
    // Out of the list of the style, in another one, and in a style that leaves it.
    const Document document =
        readRtf(rtf(R"(\pard\s1\li360 a\par\pard\s1\ls2\li360 b\par\pard\s2\li360 c\par)", tables)).document;
    for (std::size_t i = 0; i < 3; ++i) {
        CAPTURE(i);
        CHECK(lookOf(document, i).indentStart == fromTwips(360));
    }
}

TEST_CASE("rtf reader: lists of old programs") {
    const Document document =
        readRtf(
            rtf(R"(\pard{\pntext\f2\'B7\tab}{\*\pn\pnlvlblt\pnf2\pnindent0{\pntxtb\'B7}}\fi-360\li720 a\par)"
                R"({\pntext\f2\'B7\tab}b\par\pard c\par)"
                R"(\pard{\pntext\f0 1.\tab}{\*\pn\pnlvlbody\pnf0\pnindent0\pnstart1\pndec{\pntxta.}}\fi-360 d\par{\pntext\f0 2.\tab}e\par)"
                R"(\pard {\pntext x\tab}f\par)"
                R"(\pard{\*\pn\pnlvlbody\pnstart1\pndec{\pntxta.}}g\par)"))
            .document;
    CHECK(shown(document) == "a\nb\nc\nd\ne\nx\tf\ng\n");
    const std::vector<ListLabel> labels = computeListLabels(document);
    REQUIRE(labels.size() == 5);
    CHECK((labels[0].text == u"\uF0B7" && labels[2].text == u"1." && labels[3].text == u"2." &&
           labels[4].text == u"1."));
    CHECK(lookOf(document, 0).indentStart == fromTwips(720));
}

TEST_CASE("rtf reader: tables") {
    const ImportResult read = readRtf(rtf(
        R"(before\par\trowd\trgaph100\trleft-100\trhdr\trrh400\clbrdrt\brdrs\brdrw10\brdrcf1\clcbpat3\clvertalc\cellx1900\cellx3900)"
        R"(\pard\intbl a\par b\cell\pard\intbl c\cell\row)"
        R"(\trowd\trgaph100\trleft-100\trkeep\cellx3905\pard\intbl wide\cell\row\pard after\par)"));
    CHECK(shown(read.document) == "before\na\nb|c|/wide|/after\n");
    CHECK(read.report.items.empty());
    const Table& table = *tableAt(read.document, 1);
    CHECK(table.grid == std::vector<Emu>{fromTwips(2000), fromTwips(2000)});
    CHECK((table.props->indent == fromTwips(-100) && table.props->marginStart == fromTwips(100)));
    CHECK((table.rows[0]->props->repeatAsHeader == true && table.rows[0]->props->height == fromPoints(20)));
    CHECK((table.rows[1]->props->cantSplit == true && table.rows[1]->cells[0]->props->gridSpan == 2U));
    const CellProps& cell = *table.rows[0]->cells[0]->props;
    CHECK(cell.borderTop == Border{BorderStyle::Single, 4, 0, {false, 0xFF0000}});
    CHECK((!cell.borderBottom && valueOf(cell.shading).fill == Color{false, 0xFFFF00}));
    CHECK(cell.verticalAlignment == VerticalAlignment::Center);
    CHECK(read.document.stories->body()->blocks.size() == 3);

    // At the end of the file, a paragraph follows.
    CHECK(shown(readRtf(rtf(R"(\trowd\cellx1000\intbl x\cell\row)")).document) == "x|/\n");
    // A row without a format, and one without an end.
    CHECK(shown(readRtf(rtf(R"(\intbl x\cell y\cell\row\intbl z\cell\pard w\par)")).document) ==
          "x|y|/z|/w\n");
}

TEST_CASE("rtf reader: cells that go over others, and tables in tables") {
    const ImportResult merged =
        readRtf(rtf(R"(\trowd\clvmgf\cellx1000\clmgf\cellx2000\clmrg\cellx3000\intbl a\cell b\cell\cell\row)"
                    R"(\trowd\clvmrg\cellx1000\cellx2000\cellx3000\intbl\cell c\cell d\cell\row)"));
    CHECK(shown(merged.document) == "a|b|/|c|d|/\n");
    const Table& table = *tableAt(merged.document, 0);
    CHECK(table.rows[0]->cells[0]->props->verticalMerge == VerticalMerge::Start);
    CHECK(table.rows[1]->cells[0]->props->verticalMerge == VerticalMerge::Continue);
    CHECK(table.rows[0]->cells[1]->props->gridSpan == 2U);

    const ImportResult nested = readRtf(rtf(
        R"(\trowd\cellx3000\pard\intbl a\par\pard\intbl\itap2 b\nestcell c\nestcell{\*\nesttableprops\trowd\cellx500\cellx900\nestrow}{\nonesttableprops\par}\pard\intbl d\cell\row)"));
    CHECK(shown(nested.document) == "a\nb\tc\t\nd|/\n");
    CHECK(told(nested.report) == Words{"tables in tables, which become lines"});
}

TEST_CASE("rtf reader: links and other fields") {
    const ImportResult read = readRtf(rtf(
        R"(a{\field{\*\fldinst{HYPERLINK "https://example.org/a?b=1&c" \\o "tip"}}{\fldrslt{\ul b}c}}d)"
        R"({\field{\*\fldinst HYPERLINK \\l "place"}{\fldrslt e}}{\field{\*\fldinst PAGE}{\fldrslt 7}}{\field{\*\fldinst DATE}})"));
    CHECK(shown(read.document) == "abcde7\n");
    const Paragraph& paragraph = *paragraphAt(read.document, 0);
    REQUIRE(paragraph.runs.size() == 6);
    CHECK(*paragraph.runs[1].link == Link{u"https://example.org/a?b=1&c", u"", u"tip"});
    CHECK(paragraph.runs[1].link == paragraph.runs[2].link);
    CHECK(!paragraph.runs[3].link);
    CHECK(*paragraph.runs[4].link == Link{u"", u"place", u""});
    CHECK(told(read.report) == Words{"fields, which stay as text"});
}

TEST_CASE("rtf reader: what is not read is told") {
    const ImportResult read = readRtf(rtf(
        R"(a{\*\newthing x{y}}{\*\bkmkstart mark}{\*\bkmkstart _Toc1}b{\*\bkmkend mark}{\footnote note}{\header top}{\deleted gone}{\revised new})"
        R"({\object\objemb{\*\objclass Excel}{\*\objdata 0105{\*\x y}}{\result{shown}}}{\shp{\*\shpinst{\shptxt inside\par}}}{\info{\author Somebody}}{\*\generator X;}{\xe index})"));
    CHECK(shown(read.document) == "abnewshown\n");
    CHECK(told(read.report) == Words{"newthing", "bookmarks", "notes", "headers and footers",
                                     "tracked changes, which are accepted", "embedded objects", "drawings"});
    CHECK(read.report.items[0].code == LossCode::UnknownElement);
    CHECK(read.report.hasLoss());
}

TEST_CASE("rtf reader: the page, sections and tabs of the document") {
    const Document document =
        readRtf(
            rtf(R"(\paperw10000\paperh8000\landscape\margl1000\margr900\margt800\margb700\headery300\deftab500 a\par)"))
            .document;
    const SectionProps& page = *document.finalSection;
    CHECK(
        (page.pageWidth == fromTwips(10000) && page.pageHeight == fromTwips(8000) && page.landscape == true));
    CHECK((page.marginLeft == fromTwips(1000) && page.marginBottom == fromTwips(700) &&
           page.marginHeader == fromTwips(300)));
    CHECK(document.settings->defaultTabStop == fromTwips(500));

    const ImportResult sections = readRtf(rtf(R"(a\sect\sectd\sbknone b\sect\sectd c\par)"));
    CHECK(shown(sections.document) == "a\nb\n\uFFFCc\n");
    CHECK(told(sections.report) == Words{"page setup of sections"});
}

TEST_CASE("rtf reader: pictures") {
    // 3 by 2 pixels. Only the start matters here.
    const std::string png = "89504e470d0a1a0a0000000d49484452000000030000000208020000001216f14d";
    const ImportResult read = readRtf(rtf(
        R"(a{\*\shppict{\pict{\*\picprop{\sp{\sn wzDescription}{\sv A dog}}}\pngblip\picwgoal1440\pichgoal720\picscalex50 )" +
        png + R"(}}{\nonshppict{\pict\wmetafile8 0102}}b{\pict\jpegblip\bin6 )" +
        std::string("\xFF\xD8\xFF{}\\", 6) + R"(}{\pict\wmetafile8 0102}{\pict\pngblip 89504e47 0d0a1a0a})"));
    CHECK(shown(read.document) == "a\uFFFCb\uFFFC\uFFFC\n");
    const auto image = [&](std::size_t index) {
        return *std::get<Ref<Image>>(paragraphAt(read.document, 0)->objects[index]);
    };
    CHECK((image(0).width == fromPoints(36) && image(0).height == fromPoints(36)));
    CHECK((image(0).pixelWidth == 3U && image(0).pixelHeight == 2U && image(0).altText == u"A dog"));
    CHECK(image(0).blob.bytes().size() == png.size() / 2);
    CHECK(image(1).blob.bytes().size() == 6);
    REQUIRE(read.report.items.size() == 1);
    CHECK(read.report.items[0].code == LossCode::UnreadablePicture);
}

TEST_CASE("rtf reader: a piece for a document to paste into") {
    const auto slice = [](std::string_view content) {
        const std::string file =
            rtf(content, R"({\stylesheet{\fs24 Normal;}{\s1\b\fs40 heading 1;}{\s2\i\fs24 New;}})");
        MemorySource source(bytesOf(file));
        auto result = readRtfSlice(source, defaultDocument(PageSize::A4), {});
        REQUIRE(result.ok());
        return std::move(result).value().slice;
    };
    const Slice open = slice(R"(\pard\plain\fs24 one\par\s1\b\fs40 two)");
    CHECK((open.openEnd && !open.isAllText));
    CHECK(shown(open.content) == "one\ntwo\n");
    CHECK(lookAt(open.content, 0, 0).size == fromPoints(12));
    CHECK(lookAt(open.content, 1, 0).size == fromPoints(20));
    CHECK(*open.content.styles->find("Heading1") ==
          *defaultDocument(PageSize::A4).styles->find("Heading1")); // stays that of the document
    CHECK(open.content.styles->find("New") != nullptr);
    CHECK_FALSE(slice(R"(one\par)").openEnd);
    const Slice table = slice(R"(\trowd\cellx900\intbl x\cell\row)");
    CHECK((shown(table.content) == "x|/" && !table.openEnd));
    CHECK(slice("").isEmpty());
}

TEST_CASE("rtf reader: a font of signs changes text, but no names and colors") {
    const Document read =
        readRtf(R"({\rtf1\deff0{\fonttbl{\f0\fcharset2 Symbol;}{\f1 Arial;}}{\colortbl;\red1\green2\blue3;})"
                R"({\stylesheet{\s1\f0 Mine;}}\pard\s1 a\f1\cf1 b})")
            .document;
    CHECK(shown(read) == "\uF061b\n");
    CHECK(paragraphAt(read, 0)->props->style == "Mine");
    CHECK(lookAt(read, 0, 1).color == Color{false, 0x010203});
}

TEST_CASE("rtf reader: the font of the script has the code page") {
    const std::string fonts =
        R"({\fonttbl{\f0 Arial;}{\f13\fcharset128 MS Mincho;}{\f14\fcharset204 Arial;}})";
    const auto read = [&fonts](const std::string& content) {
        return readRtf("{\\rtf1\\ansi\\deff0" + fonts + content + "}");
    };
    const auto isTold = [](const ImportResult& result) {
        return std::ranges::any_of(result.report.items, [](const LossItem& each) {
            return each.code == LossCode::Encoding && each.severity == LossSeverity::Lost;
        });
    };
    for (const char* words : {R"(\loch\af0\hich\af0\dbch\f13 )", R"(\loch\f0\hich\af0\dbch\af13 )"}) {
        const ImportResult result = read(words + std::string(R"(\'93\'fa\'96\'7b)"));
        CHECK(shown(result.document) == "\uFFFD\uFFFD\n");
        CHECK(isTold(result));
    }
    CHECK(shown(read(R"(\dbch\af13\hich\af14\loch\af0 \'e9\hich \'e9\loch a)").document) ==
          "\u00E9\u0439a\n");
    CHECK(shown(read(R"(\dbch\af13\loch\f0 \'e9)").document) == "\u00E9\n");
    // Half of the width, which has one byte.
    const ImportResult half = read(R"(\f13 \'b1\'b2a)");
    CHECK(shown(half.document) == "\uFF71\uFF72a\n");
    CHECK_FALSE(isTold(half));
    CHECK(isTold(read(R"(\f13 \'fd)")));
}

TEST_CASE("rtf reader: text that is there for old programs and in Unicode") {
    CHECK(shown(readRtf(rtf(R"(a{\upr{caf?}{\*\ud{caf\u233 ?}}}b)")).document) == "acaf\u00E9b\n");
    CHECK(shown(readRtf(rtf(R"(a{\upr}b{\upr c}{\upr{d}}e)")).document) == "abce\n");
}

TEST_CASE("rtf reader: paragraphs with the same tab stops share their formatting") {
    const Document read = readRtf(rtf(R"(\pard\tx560\tx1120 a\par\pard\tx560\tx1120 b\par)")).document;
    CHECK(paragraphAt(read, 0)->props == paragraphAt(read, 1)->props);
}

TEST_CASE("rtf reader: a piece without content, and what a piece has lost") {
    const auto piece = [](const std::string& content) {
        MemorySource source(bytesOf(content));
        auto result = readRtfSlice(source, defaultDocument(PageSize::A4), {});
        REQUIRE(result.ok());
        return std::move(result).value();
    };
    for (const char* empty :
         {R"(\pard{\pict\wmetafile8 010009000003}\par)", R"( \par)", R"(\trowd\cellx900\intbl\cell\row)"})
        CHECK(piece(rtf(empty)).slice.isEmpty());
    CHECK_FALSE(piece(rtf(R"(\page)")).slice.isEmpty());
    const RtfPiece some = piece(rtf(R"(a{\footnote b}{\footnote c}{\header d}\par)"));
    CHECK(told(some.report) == std::vector<std::string>{"notes", "headers and footers"});
    CHECK(piece("{\\rtf1 a").report.items.size() == 1); // the end is missing
}
