#pragma once

#include "support/docx_file.h"

#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace de::test {

// The parts of a .docx file as Word could have saved it: valid by the schema, with each kind of content once
// at least, also what Editions only keeps, such as a chart, an equation, controls and custom XML.
inline std::vector<RawEntry> fullDocx() {
    const auto runOf = [](const std::string& text, const std::string& look = "") {
        return "<w:r>" + (look.empty() ? "" : "<w:rPr>" + look + "</w:rPr>") +
               "<w:t xml:space=\"preserve\">" + text + "</w:t></w:r>";
    };
    const auto lineOf = [](const std::string& inside, const std::string& look = "") {
        return "<w:p>" + (look.empty() ? "" : "<w:pPr>" + look + "</w:pPr>") + inside + "</w:p>";
    };
    auto by = [id = 100](const std::string& name, const std::string& author,
                         const std::string& inside) mutable {
        return "<w:" + name + " w:id=\"" + std::to_string(++id) + "\" w:author=\"" + author +
               "\" w:date=\"2026-01-02T03:04:05Z\" w16du:dateUtc=\"2026-01-02T01:04:05Z\" "
               "xmlns:w16du=\"http://schemas.microsoft.com/office/word/2023/wordml/word16du\">" +
               inside + "</w:" + name + ">";
    };
    const auto fieldChar = [](const std::string& type) {
        return "<w:r><w:fldChar w:fldCharType=\"" + type + "\"/></w:r>";
    };
    const auto field = [&](const std::string& code, const std::string& result) {
        return fieldChar("begin") + "<w:r><w:instrText xml:space=\"preserve\"> " + code +
               " </w:instrText></w:r>" + fieldChar("separate") + result + fieldChar("end");
    };
    const auto graphic = [](const std::string& uri, const std::string& inside) {
        return "<a:graphic xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\"><a:graphicData "
               "uri=\"" +
               uri + "\">" + inside + "</a:graphicData></a:graphic>";
    };
    const std::string pictureName = "http://schemas.openxmlformats.org/drawingml/2006/picture";
    const std::string picture = graphic(
        pictureName,
        "<pic:pic xmlns:pic=\"" + pictureName +
            "\"><pic:nvPicPr><pic:cNvPr id=\"5\" name=\"Dot\"/><pic:cNvPicPr/></pic:nvPicPr><pic:blipFill>"
            "<a:blip "
            "r:embed=\"image1\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill><pic:spPr><a:xfrm>"
            "<a:off x=\"0\" y=\"0\"/><a:ext cx=\"254000\" cy=\"254000\"/></a:xfrm><a:prstGeom prst=\"rect\">"
            "<a:avLst/></a:prstGeom><a:effectLst><a:glow rad=\"63500\"><a:srgbClr val=\"FF0000\"/></a:glow>"
            "</a:effectLst></pic:spPr></pic:pic>");
    const std::string extent = "<wp:extent cx=\"254000\" cy=\"254000\"/>";
    const std::string inLine = "<w:r><w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\">" +
                               extent + "<wp:docPr id=\"5\" name=\"Dot\" descr=\"A dot\"/>" + picture +
                               "</wp:inline></w:drawing></w:r>";
    const std::string floating =
        "<w:r><w:drawing><wp:anchor distT=\"0\" distB=\"0\" distL=\"114300\" distR=\"114300\" "
        "simplePos=\"0\" "
        "relativeHeight=\"3\" behindDoc=\"0\" locked=\"0\" layoutInCell=\"1\" "
        "allowOverlap=\"1\"><wp:simplePos "
        "x=\"0\" y=\"0\"/><wp:positionH relativeFrom=\"margin\"><wp:align>right</wp:align></wp:positionH>"
        "<wp:positionV relativeFrom=\"paragraph\"><wp:posOffset>12700</wp:posOffset></wp:positionV>" +
        extent + "<wp:wrapSquare wrapText=\"bothSides\"/><wp:docPr id=\"6\" name=\"Dot 2\"/>" + picture +
        "</wp:anchor></w:drawing></w:r>";
    const std::string chartUri = "http://schemas.openxmlformats.org/drawingml/2006/chart";
    const std::string chart =
        "<w:r><w:drawing><wp:inline><wp:extent cx=\"2540000\" cy=\"1270000\"/><wp:docPr "
        "id=\"7\" name=\"Chart\"/>" +
        graphic(chartUri, "<c:chart xmlns:c=\"" + chartUri + "\" r:id=\"chart1\"/>") +
        "</wp:inline></w:drawing></w:r>";
    const std::string equation =
        "<m:oMath><m:f><m:num><m:r><m:t>a</m:t></m:r></m:num><m:den><m:r><m:t>b</m:t>"
        "</m:r></m:den></m:f></m:oMath>";
    const std::string box =
        "<w:r><mc:AlternateContent><mc:Choice Requires=\"w14\"><w:sym w:font=\"Symbol\" w:char=\"F0B7\"/>"
        "</mc:Choice><mc:Fallback><w:sym w:font=\"Symbol\" w:char=\"F0B8\"/></mc:Fallback>"
        "</mc:AlternateContent></w:r>";
    const auto control = [](const std::string& id, const std::string& more, const std::string& inside) {
        return "<w:sdt><w:sdtPr><w:alias w:val=\"Control " + id + "\"/><w:id w:val=\"" + id + "\"/>" + more +
               "</w:sdtPr><w:sdtContent>" + inside + "</w:sdtContent></w:sdt>";
    };
    const auto boxOf = [&](const std::string& look, const std::string& text) {
        return "<w:tc><w:tcPr><w:tcW w:w=\"2000\" w:type=\"dxa\"/>" + look + "</w:tcPr>" +
               lineOf(runOf(text)) + "</w:tc>";
    };
    const std::string table =
        "<w:tbl><w:tblPr><w:tblStyle w:val=\"Grid\"/><w:tblW w:w=\"6000\" w:type=\"dxa\"/><w:tblLook "
        "w:val=\"04A0\"/></w:tblPr><w:tblGrid><w:gridCol w:w=\"2000\"/><w:gridCol w:w=\"2000\"/><w:gridCol "
        "w:w=\"2000\"/></w:tblGrid><w:tr><w:trPr><w:cantSplit/><w:tblHeader/></w:trPr>" +
        boxOf("<w:gridSpan w:val=\"2\"/>", "wide") + boxOf("<w:vMerge w:val=\"restart\"/>", "tall") +
        "</w:tr>" +
        control("41", "",
                "<w:tr><w:trPr>" + by("ins", "Ann", "") + "</w:trPr>" + boxOf("", "one") +
                    control("42", "",
                            boxOf("<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"FFEE00\"/>", "two")) +
                    boxOf("<w:vMerge/>", "") + "</w:tr>") +
        "</w:tbl>";
    const std::string size = "<w:pgSz w:w=\"11906\" w:h=\"16838\"/><w:pgMar w:top=\"1440\" w:right=\"1440\" "
                             "w:bottom=\"1440\" w:left=\"1440\" w:header=\"708\" w:footer=\"708\" "
                             "w:gutter=\"0\"/>";
    const auto range = [](const std::string& kind, const std::string& id, const std::string& name) {
        return "<w:" + kind + "RangeStart w:id=\"" + id +
               "\" w:author=\"Bo\" w:date=\"2026-01-02T03:04:05Z\" w:name=\"" + name + "\"/>";
    };
    const std::string body =
        lineOf("<w:bookmarkStart w:id=\"1\" w:name=\"_Toc1\"/>" + runOf("Heading here") +
                   "<w:bookmarkEnd w:id=\"1\"/>",
               "<w:pStyle w:val=\"Heading1\"/><w:keepNext/>") +
        lineOf(fieldChar("begin") +
               "<w:r><w:instrText xml:space=\"preserve\"> TOC \\o \"1-3\" \\h </w:instrText></w:r>" +
               fieldChar("separate") + "<w:hyperlink w:anchor=\"_Toc1\">" + runOf("Heading here") +
               "<w:r><w:tab/></w:r>" + field("PAGEREF _Toc1 \\h", runOf("1")) + "</w:hyperlink>") +
        lineOf(fieldChar("end")) +
        lineOf(
            runOf("Plain ") + runOf("bold", "<w:b/><w:bCs/>") +
                runOf(" glow", "<w14:glow w14:rad=\"63500\"><w14:srgbClr w14:val=\"FF0000\"/></w14:glow>") +
                runOf(" themed", "<w:rFonts w:asciiTheme=\"minorHAnsi\"/><w:color w:val=\"4472C4\" "
                                 "w:themeColor=\"accent1\"/><w:sz w:val=\"28\"/>") +
                " <w:hyperlink r:id=\"link1\" w:tooltip=\"tip\" w:history=\"1\">" + runOf("a link") +
                "</w:hyperlink>" + runOf(" note") + "<w:r><w:footnoteReference w:id=\"2\"/></w:r>" +
                runOf(" end") + "<w:r><w:endnoteReference w:id=\"2\"/></w:r>",
            "<w:tabs><w:tab w:val=\"left\" w:pos=\"720\"/></w:tabs><w:spacing w:before=\"120\" "
            "w:beforeLines=\"50\"/><w:textAlignment w:val=\"center\"/>") +
        lineOf(equation + runOf(" after the equation ") + chart + inLine + floating + box) +
        lineOf(runOf("item one"), "<w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"1\"/></w:numPr>") +
        lineOf(runOf("item two"), "<w:numPr><w:ilvl w:val=\"1\"/><w:numId w:val=\"1\"/></w:numPr>") +
        lineOf("<w:commentRangeStart w:id=\"3\"/>" + runOf("commented") +
               "<w:commentRangeEnd w:id=\"3\"/><w:r><w:commentReference w:id=\"3\"/></w:r>"
               "<w:r><w:commentReference w:id=\"4\"/></w:r>") +
        lineOf(by("ins", "Ann", runOf("added ")) +
                   by("del", "Bo", "<w:r><w:delText>removed</w:delText></w:r>") +
                   by("ins", "Ann", by("del", "Bo", "<w:r><w:delText>both</w:delText></w:r>")) +
                   "<w:r><w:rPr><w:i/>" + by("rPrChange", "Cy", "<w:rPr><w:b/></w:rPr>") +
                   "</w:rPr><w:t>formatted</w:t></w:r>",
               "<w:jc w:val=\"center\"/>" + by("pPrChange", "Cy", "<w:pPr><w:jc w:val=\"left\"/></w:pPr>")) +
        lineOf(range("moveFrom", "201", "move1") + by("moveFrom", "Bo", runOf("moved text")) +
               "<w:moveFromRangeEnd w:id=\"201\"/>" + runOf("stays ") + range("moveTo", "202", "move1") +
               by("moveTo", "Bo", runOf("moved text")) + "<w:moveToRangeEnd w:id=\"202\"/>") +
        table + control("43", "<w:text/>", lineOf(runOf("in a control"))) +
        lineOf(runOf("one ") +
                   control("44", "<w:dropDownList><w:listItem w:value=\"a\"/></w:dropDownList>", runOf("a")) +
                   field("DATE \\@ \"yyyy\"", runOf("2026")),
               "<w:sectPr><w:headerReference w:type=\"default\" r:id=\"header1\"/><w:footerReference "
               "w:type=\"default\" r:id=\"footer1\"/>" +
                   size + "<w:cols w:num=\"2\" w:space=\"708\"/></w:sectPr>") +
        lineOf(runOf("last") + "<w:r><w:br/></w:r>" + runOf(" line") +
               "<w:r><w:noBreakHyphen/><w:br w:type=\"page\"/></w:r>") +
        "<w:sectPr>" + size +
        "<w:cols w:space=\"708\"/><w:titlePg/><w:docGrid w:linePitch=\"360\"/></w:sectPr>";

    const std::string stylesInside =
        "<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:asciiTheme=\"minorHAnsi\" "
        "w:hAnsiTheme=\"minorHAnsi\"/>"
        "<w:sz w:val=\"22\"/><w:lang w:val=\"en-GB\"/></w:rPr></w:rPrDefault><w:pPrDefault><w:pPr><w:spacing "
        "w:after=\"160\" w:line=\"259\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>"
        "<w:latentStyles w:defLockedState=\"0\"><w:lsdException w:name=\"Normal\"/></w:latentStyles>"
        "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name "
        "w:val=\"Normal\"/><w:qFormat/>"
        "</w:style><w:style w:type=\"paragraph\" w:styleId=\"Heading1\"><w:name w:val=\"heading "
        "1\"/><w:basedOn "
        "w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:uiPriority w:val=\"9\"/><w:qFormat/><w:rsid "
        "w:val=\"00AB12CD\"/><w:pPr><w:keepNext/><w:outlineLvl w:val=\"0\"/></w:pPr><w:rPr><w:sz "
        "w:val=\"32\"/>"
        "</w:rPr></w:style><w:style w:type=\"table\" w:styleId=\"Grid\"><w:name w:val=\"Table "
        "Grid\"/><w:tblPr>"
        "<w:tblBorders><w:top w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/><w:insideH "
        "w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"auto\"/></w:tblBorders></w:tblPr><w:tblStylePr "
        "w:type=\"firstRow\"><w:rPr><w:b/></w:rPr></w:tblStylePr></w:style>";
    const std::string lists =
        "<w:abstractNum w:abstractNumId=\"0\"><w:nsid w:val=\"12345678\"/><w:multiLevelType "
        "w:val=\"multilevel\"/><w:lvl w:ilvl=\"0\"><w:start w:val=\"1\"/><w:numFmt "
        "w:val=\"decimal\"/><w:lvlText "
        "w:val=\"%1.\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"720\" "
        "w:hanging=\"360\"/></w:pPr></w:lvl>"
        "<w:lvl w:ilvl=\"1\"><w:start w:val=\"1\"/><w:numFmt w:val=\"lowerLetter\"/><w:lvlText "
        "w:val=\"%2)\"/>"
        "<w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"1440\" "
        "w:hanging=\"360\"/></w:pPr></w:lvl></w:abstractNum>"
        "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>";
    const auto separators = [&](const std::string& kind) {
        const auto one = [&](const std::string& type, const std::string& id) {
            return "<w:" + kind + " w:type=\"" + type + "\" w:id=\"" + id + "\"><w:p><w:r><w:" + type +
                   "/></w:r></w:p></w:" + kind + ">";
        };
        return one("separator", "-1") + one("continuationSeparator", "0");
    };
    const auto comment = [&](const std::string& id, const std::string& author, const std::string& text) {
        return "<w:comment w:id=\"" + id + "\" w:author=\"" + author +
               "\" w:date=\"2026-01-02T03:04:05Z\" w:initials=\"" + author.substr(0, 1) +
               "\"><w:p w14:paraId=\"0000000" + id + "\"><w:r><w:annotationRef/></w:r>" + runOf(text) +
               "</w:p></w:comment>";
    };
    std::vector<RawEntry> entries = entriesOf(
        rootOf("document", "<w:body>" + body + "</w:body>"),
        {styles(stylesInside), numbering(lists),
         headerPart("header1",
                    lineOf(runOf("Head ") + field("PAGE", runOf("1")) + "<w:hyperlink r:id=\"link1\">" +
                           runOf("other link") + "</w:hyperlink>")),
         footerPart("footer1", lineOf(runOf("Foot"))),
         settings(
             "<w:zoom w:percent=\"100\"/><w:trackRevisions/><w:defaultTabStop w:val=\"708\"/>"
             "<w:characterSpacingControl w:val=\"doNotCompress\"/><w:footnotePr><w:footnote w:id=\"-1\"/>"
             "<w:footnote w:id=\"0\"/></w:footnotePr><w:endnotePr><w:endnote w:id=\"-1\"/><w:endnote "
             "w:id=\"0\"/></w:endnotePr><w:compat><w:compatSetting w:name=\"compatibilityMode\" "
             "w:uri=\"http://schemas.microsoft.com/office/word\" w:val=\"15\"/></w:compat><w:rsids><w:rsid "
             "w:val=\"00AB12CD\"/></w:rsids>"),
         media("image1", pngFile()),
         notes(separators("footnote") + "<w:footnote w:id=\"2\"><w:p><w:r><w:footnoteRef/></w:r>" +
               runOf(" The note") + "</w:p></w:footnote>"),
         wordPart("endnotes", "endnotes",
                  rootOf("endnotes", separators("endnote") +
                                         "<w:endnote w:id=\"2\"><w:p><w:r><w:endnoteRef/></w:r>" +
                                         runOf(" The endnote") + "</w:p></w:endnote>")),
         comments(comment("3", "Ann", "What is this") + comment("4", "Bo", "A reply")),
         extended("<c:commentEx c:paraId=\"00000003\" c:done=\"0\"/><c:commentEx c:paraId=\"00000004\" "
                  "c:paraIdParent=\"00000003\" c:done=\"0\"/>"),
         ids("<c:commentId c:paraId=\"00000003\" c:durableId=\"2C9A0001\"/>"),
         DocxPart{"chart1", "chart", "word/charts/chart1.xml",
                  "application/vnd.openxmlformats-officedocument.drawingml.chart+xml",
                  "<c:chartSpace xmlns:c=\"" + chartUri +
                      "\"><c:chart><c:plotArea><c:layout/></c:plotArea></c:chart></c:chartSpace>"},
         DocxPart{"custom", "customXml", "customXml/item1.xml", "application/xml",
                  "<x xmlns=\"urn:c\">  spaces  </x>"}},
        {relationshipTo("link1", "hyperlink", "https://example.org/?a=1&amp;b=2") +
             " TargetMode=\"External\"",
         relationshipTo("mystery", "urn:example:mystery", "mystery/data.bin")});
    entries.push_back({"word/mystery/data.bin", std::string("\0\1\2\3 bytes", 10)});
    entries.push_back({"word/_rels/header1.xml.rels",
                       relationshipsPart({relationshipTo("link1", "hyperlink", "https://example.org/other") +
                                          " TargetMode=\"External\""})});
    entries.push_back(
        {"docProps/core.xml",
         "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/"
         "core-properties\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
         "xmlns:dcterms=\"http://purl.org/dc/terms/\" "
         "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\"><dc:title>Title</dc:title>"
         "<dc:creator>Ann</dc:creator><cp:lastModifiedBy>Bo</cp:lastModifiedBy><dcterms:modified "
         "xsi:type=\"dcterms:W3CDTF\">2026-01-02T03:04:05Z</dcterms:modified></cp:coreProperties>"});
    entryNamed(entries, "_rels/.rels").packed = relationshipsPart(
        {relationshipTo("rId1", "officeDocument", "word/document.xml"),
         relationshipTo(
             "rId2", "http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties",
             "docProps/core.xml")});
    std::string& types = entryNamed(entries, "[Content_Types].xml").packed;
    types.insert(types.find("<Override"),
                 "<Default Extension=\"bin\" ContentType=\"application/octet-stream\"/><Override "
                 "PartName=\"/docProps/core.xml\" "
                 "ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>");
    return entries;
}

} // namespace de::test
