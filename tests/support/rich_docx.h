#pragma once

#include "support/docx_file.h"

#include <string>
#include <vector>

namespace de::test {

// The parts of a .docx file with every element that the importer knows, once at least. The order is that of
// the archive: content types, relationships, the main part and its relationships, then the others.
inline std::vector<RawEntry> richDocx() {
    const std::string border = "<w:top w:val=\"single\" w:sz=\"4\"/><w:left w:val=\"single\"/>";
    // A change of properties, with the old ones.
    const auto change = [](const std::string& name, const std::string& inside) {
        return "<w:" + name + "Change w:id=\"9\" w:author=\"Ann\"><w:" + name + ">" + inside + "</w:" + name +
               "></w:" + name + "Change>";
    };
    const std::string look =
        "<w:pPr><w:pStyle w:val=\"A\"/><w:keepNext/><w:framePr w:w=\"5\"/><w:numPr><w:ilvl "
        "w:val=\"0\"/><w:numId "
        "w:val=\"1\"/></w:numPr><w:pBdr>" +
        border +
        "<w:bar w:val=\"single\"/></w:pBdr><w:shd w:val=\"pct10\" w:fill=\"FF0000\"/><w:tabs><w:tab "
        "w:val=\"left\" w:pos=\"720\"/></w:tabs><w:spacing w:before=\"5\" w:line=\"240\"/><w:ind "
        "w:left=\"5\" "
        "w:hanging=\"5\"/><w:jc w:val=\"both\"/><w:outlineLvl w:val=\"1\"/>";
    const std::string run =
        "<w:rPr><w:rStyle w:val=\"C\"/><w:rFonts w:ascii=\"Arial\"/><w:b/><w:color w:val=\"00FF00\"/><w:sz "
        "w:val=\"24\"/><w:highlight w:val=\"red\"/><w:u w:val=\"single\"/><w:vertAlign "
        "w:val=\"baseline\"/><w:lang "
        "w:val=\"en-US\"/></w:rPr>";
    const std::string size = "<w:pgSz w:w=\"12240\" w:h=\"15840\"/><w:pgMar w:top=\"1440\" w:left=\"1440\"/>";
    const std::string references = "<w:headerReference w:type=\"default\" r:id=\"h1\"/><w:footerReference "
                                   "w:type=\"first\" r:id=\"f1\"/>";
    const std::string drawing =
        "<w:drawing><wp:anchor distT=\"0\" behindDoc=\"0\"><wp:positionH "
        "relativeFrom=\"page\"><wp:posOffset>5"
        "</wp:posOffset></wp:positionH><wp:extent cx=\"9\" cy=\"9\"/><wp:wrapSquare "
        "wrapText=\"left\"/><wp:docPr "
        "id=\"1\" descr=\"d\"/><a:graphic><a:graphicData uri=\"u\"><pic:pic><pic:blipFill><a:blip "
        "r:embed=\"i1\"/>"
        "<a:srcRect l=\"5\"/></pic:blipFill></pic:pic></a:graphicData></a:graphic></wp:anchor></w:drawing>";
    const std::string cell = "<w:tcPr><w:tcW w:w=\"5\" w:type=\"dxa\"/><w:gridSpan w:val=\"1\"/><w:vMerge "
                             "w:val=\"restart\"/><w:tcBorders>" +
                             border +
                             "</w:tcBorders><w:tcMar><w:top w:w=\"5\" w:type=\"dxa\"/></w:tcMar><w:vAlign "
                             "w:val=\"top\"/></w:tcPr>";
    const std::string tableLook =
        "<w:tblPr><w:tblStyle w:val=\"T\"/><w:tblW w:w=\"5\" w:type=\"dxa\"/><w:tblBorders>" + border +
        "</w:tblBorders><w:tblLayout w:type=\"fixed\"/><w:tblCellMar><w:left w:w=\"5\" "
        "w:type=\"dxa\"/></w:tblCellMar><w:tblLook w:val=\"04A0\"/>" +
        change("tblPr", "<w:tblInd w:w=\"5\"/>") + "</w:tblPr>";
    const std::string table =
        "<w:tbl>" + tableLook +
        "<w:tblGrid><w:gridCol w:w=\"5\"/><w:gridCol w:w=\"5\"/></w:tblGrid><w:bookmarkStart "
        "w:id=\"1\"/><w:tr>"
        "<w:tblPrEx><w:tblW w:w=\"1\"/></w:tblPrEx><w:trPr><w:cantSplit/><w:trHeight "
        "w:val=\"5\"/><w:ins w:id=\"4\"/><w:del w:id=\"5\"/>" +
        change("trPr", "<w:hidden/>") + "</w:trPr><w:tc>" + cell +
        "<w:p/></w:tc><w:sdt><w:sdtContent><w:tc><w:tcPr><w:cellIns w:id=\"4\"/><w:cellDel w:id=\"5\"/>" +
        change("tcPr", "<w:noWrap/>") +
        "</w:tcPr><w:p/></w:tc></w:sdtContent></w:sdt></w:tr><w:sdt><w:sdtPr/>"
        "<w:sdtContent><w:tr><w:tc><w:tcPr><w:hMerge "
        "w:val=\"restart\"/></w:tcPr><w:p/></w:tc><w:tc><w:tcPr><w:tcW "
        "w:w=\"5\"/><w:hMerge/></w:tcPr><w:p><w:pPr><w:keepNext/></w:pPr></w:p></w:tc></w:tr></"
        "w:sdtContent></w:sdt></w:tbl>";
    // The forms that a field can take: Field, link, one object, markers, a block, and w:fldSimple.
    const auto field = [](const std::string& code, const std::string& data, const std::string& result) {
        return "<w:r><w:rPr><w:b/></w:rPr><w:fldChar w:fldCharType=\"begin\">" + data +
               "</w:fldChar><w:instrText>" + code +
               "</w:instrText></w:r><w:r><w:fldChar w:fldCharType=\"separate\"/></w:r>" + result +
               "<w:r><w:rPr><w:i/></w:rPr><w:fldChar w:fldCharType=\"end\"/></w:r>";
    };
    const std::string text = "<w:r><w:t>f</w:t></w:r>";
    const std::string fields = "<w:p>" + field("PAGE", "", text) + field("HYPERLINK a", "", text) +
                               field("FORMCHECKBOX", "<w:ffData><w:checkBox/></w:ffData>", "") +
                               field("FORMTEXT", "<w:ffData/>", text) + "<w:fldSimple w:instr=\"SEQ a\">" +
                               text + "</w:fldSimple><w:fldSimple w:instr=\"HYPERLINK b\">" + text +
                               "</w:fldSimple><w:fldSimple w:instr=\"PAGE\"><w:fldData>AA</w:fldData>" +
                               text + "</w:fldSimple></w:p><w:p>" +
                               field("TOC", "", text + "</w:p><w:p>" + text) + "</w:p>";
    const std::string mentions =
        "<w:p><w:bookmarkStart w:id=\"5\" w:name=\"n\"/><w:commentRangeStart w:id=\"1\"/>" + text +
        "<w:commentRangeEnd w:id=\"1\"/><w:bookmarkEnd "
        "w:id=\"5\"/><w:r><w:rPr><w:b/></w:rPr><w:commentReference "
        "w:id=\"1\"/></w:r><w:r><w:commentReference w:id=\"2\"/><w:footnoteReference "
        "w:id=\"2\"/><w:endnoteReference w:id=\"2\"/></w:r></w:p>";
    const auto comment = [&](const std::string& id) {
        return "<w:comment w:id=\"" + id +
               "\" w:author=\"A\" w:initials=\"A\" w:date=\"d\"><w:p w14:paraId=\"" + id +
               "\"><w:r><w:rPr><w:b/></w:rPr><w:annotationRef/></w:r>" + text + "</w:p></w:comment>";
    };
    const std::string document =
        "<w:background w:color=\"FFFFFF\"/><w:body><w:p>" + look +
        "<w:rPr><w:ins w:id=\"2\"/><w:moveFrom w:id=\"3\"/><w:b/>" + change("rPr", "<w:i/>") +
        "</w:rPr><w:sectPr>" + references + size + change("sectPr", "<w:titlePg/>") + "</w:sectPr>" +
        change("pPr", "<w:keepLines/>") +
        "</w:pPr><w:moveFromRangeStart w:id=\"7\" w:name=\"m\"/><w:moveFrom "
        "w:id=\"8\"><w:r><w:delText>m</w:delText>"
        "</w:r></w:moveFrom><w:moveFromRangeEnd w:id=\"7\"/><w:r>" +
        run + "<w:t>text</w:t><w:tab/><w:br w:type=\"page\"/><w:sym w:font=\"x\"/>" + drawing +
        "</w:r><w:hyperlink "
        "w:anchor=\"b\"><w:r><w:t>l</w:t></w:r></w:hyperlink><w:sdt><w:sdtPr/><w:sdtContent>"
        "<w:r><w:t>s</w:t></w:r></w:sdtContent></w:sdt><w:permStart w:id=\"1\"/><w:permEnd w:id=\"1\"/>"
        "<w:del w:id=\"5\"><w:r><w:rPr>" +
        change("rPr", "<w:b/>") + "</w:rPr><w:delText>d</w:delText></w:r></w:del></w:p>" + fields + mentions +
        table +
        "<w:moveToRangeStart w:id=\"8\" w:name=\"m\"/><w:moveToRangeEnd w:id=\"8\"/><w:bookmarkEnd "
        "w:id=\"1\"/><w:sdt><w:sdtPr><w:alias w:val=\"a\"/></w:sdtPr><w:sdtContent><w:p/>"
        "</w:sdtContent></w:sdt><w:altChunk r:id=\"none\"/><w:p/><w:sectPr>" +
        size +
        "<w:footnotePr><w:numFmt w:val=\"decimal\"/></w:footnotePr><w:type w:val=\"oddPage\"/><w:cols "
        "w:num=\"2\" "
        "w:equalWidth=\"0\"><w:col w:w=\"5\"/><w:col w:w=\"5\"/></w:cols><w:pgNumType "
        "w:start=\"5\"/><w:titlePg/>"
        "</w:sectPr></w:body>";
    const std::string sheet =
        "<w:docDefaults><w:rPrDefault>" + run +
        "</w:rPrDefault><w:pPrDefault><w:pPr><w:keepLines/></w:pPr>"
        "</w:pPrDefault></w:docDefaults><w:latentStyles/><w:style w:type=\"paragraph\" w:default=\"1\" "
        "w:styleId=\"A\"><w:name w:val=\"Normal\"/><w:basedOn w:val=\"B\"/><w:next w:val=\"A\"/><w:link "
        "w:val=\"C\"/><w:uiPriority w:val=\"5\"/><w:semiHidden/><w:qFormat/><w:pPr><w:keepNext/></w:pPr>" +
        run +
        "</w:style><w:style w:type=\"character\" w:styleId=\"C\"/><w:style w:type=\"table\" "
        "w:styleId=\"T\">" +
        tableLook + "<w:trPr><w:cantSplit/></w:trPr>" + cell +
        "<w:tblStylePr w:type=\"firstRow\"><w:rPr><w:b/></w:rPr>" + tableLook + "</w:tblStylePr></w:style>";
    const std::string lists =
        "<w:numPicBullet w:numPicBulletId=\"0\"/><w:abstractNum w:abstractNumId=\"1\"><w:multiLevelType "
        "w:val=\"multilevel\"/><w:lvl w:ilvl=\"0\"><w:start w:val=\"1\"/>"
        "<mc:AlternateContent><mc:Choice Requires=\"w14\"/><mc:Fallback><w:numFmt w:val=\"decimalZero\"/>"
        "</mc:Fallback></mc:AlternateContent><w:suff "
        "w:val=\"tab\"/><w:lvlText w:val=\"%1.\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind "
        "w:left=\"5\"/></w:pPr><w:rPr>"
        "<w:b/></w:rPr></w:lvl></w:abstractNum><w:num w:numId=\"1\"><w:abstractNumId "
        "w:val=\"1\"/><w:lvlOverride "
        "w:ilvl=\"0\"><w:startOverride w:val=\"5\"/><w:lvl w:ilvl=\"0\"/></w:lvlOverride></w:num>";
    return entriesOf(
        rootOf("document", document),
        {styles(sheet),
         numbering(lists),
         headerPart("h1", "<w:p><w:r><w:t>h</w:t></w:r></w:p>"),
         footerPart("f1", "<w:p/>"),
         settings("<w:evenAndOddHeaders/>"),
         media("i1", "PNG"),
         notes("<w:footnote w:id=\"2\"><w:p><w:r><w:rPr><w:b/></w:rPr><w:footnoteRef/></w:r>" + text +
               "</w:p></w:footnote>"),
         comments(comment("1") + comment("2")),
         extended("<c:commentEx c:paraId=\"1\" c:done=\"1\"/><c:commentEx c:paraId=\"2\" "
                  "c:paraIdParent=\"1\"/>"),
         ids("<c:commentId c:paraId=\"1\" c:durableId=\"7\"/>"),
         extensible("<c:commentExtensible c:durableId=\"7\" c:dateUtc=\"u\"/>"),
         companion("people", "2011", "people", "2012/wordml",
                   "<c:person c:author=\"A\"/><c:person c:author=\"Ann\"><c:presenceInfo "
                   "c:providerId=\"AD\" c:userId=\"a\"/></c:person>"),
         wordPart("endnotes", "endnotes",
                  rootOf("endnotes", "<w:endnote w:type=\"separator\" w:id=\"-1\"><w:p/></w:endnote>"
                                     "<w:endnote w:id=\"2\"><w:p>" +
                                         text + "</w:p></w:endnote>")),
         {"theme", "theme", "word/theme.xml", "application/vnd.openxmlformats-officedocument.theme+xml",
          "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\">"
          "<a:themeElements><a:clrScheme name=\"c\"/><a:fontScheme name=\"f\"><a:majorFont><a:latin "
          "typeface=\"M\"/></a:majorFont><a:minorFont><a:latin typeface=\"N\"/></a:minorFont>"
          "</a:fontScheme></a:themeElements></a:theme>"}});
}

} // namespace de::test
