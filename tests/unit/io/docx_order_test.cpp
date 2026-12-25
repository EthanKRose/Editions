#include "io/docx/property_rules.h"

#include <catch2/catch_test_macros.hpp>

#include <span>
#include <string>

using namespace de;

namespace {

template <class P> std::string namesOf(std::span<const ChildRule<P>> rules) {
    std::string result;
    for (const ChildRule<P>& rule : rules)
        result.append(result.empty() ? "" : " ").append(rule.name);
    return result;
}

} // namespace

// Written out from the schema (ISO/IEC 29500-4, wml.xsd), not from the tables: Word calls a file damaged
// whose elements are in another order.
TEST_CASE("docx: the tables of the elements are in the order of the schema") {
    CHECK(namesOf(paragraphRules()) ==
          "pStyle keepNext keepLines pageBreakBefore framePr widowControl numPr suppressLineNumbers pBdr shd "
          "tabs suppressAutoHyphens kinsoku wordWrap overflowPunct topLinePunct autoSpaceDE autoSpaceDN bidi "
          "adjustRightInd snapToGrid spacing ind contextualSpacing mirrorIndents suppressOverlap jc "
          "textDirection textAlignment textboxTightWrap outlineLvl divId cnfStyle rPr sectPr pPrChange");
    CHECK(
        namesOf(runRules()) ==
        "ins del moveFrom moveTo rStyle rFonts b bCs i iCs caps smallCaps strike dstrike outline shadow "
        "emboss imprint noProof snapToGrid vanish webHidden color spacing w kern position sz szCs highlight "
        "u effect bdr shd fitText vertAlign rtl cs em lang eastAsianLayout specVanish oMath rPrChange");
    CHECK(namesOf(paragraphNumberRules()) == "ilvl numId numberingChange ins");
    CHECK(namesOf(paragraphBorderRules()) == "top left bottom right between bar");
    CHECK(namesOf(tableRules()) ==
          "tblStyle tblpPr tblOverlap bidiVisual tblStyleRowBandSize tblStyleColBandSize tblW jc "
          "tblCellSpacing tblInd tblBorders shd tblLayout tblCellMar tblLook tblCaption tblDescription "
          "tblPrChange");
    CHECK(namesOf(tableBorderRules()) == "top start left bottom end right insideH insideV");
    CHECK(namesOf(tableMarginRules()) == "top start left bottom end right");
    CHECK(namesOf(rowRules()) == "cnfStyle divId gridBefore gridAfter wBefore wAfter cantSplit trHeight "
                                 "tblHeader tblCellSpacing jc hidden ins del trPrChange");
    CHECK(namesOf(cellRules()) ==
          "cnfStyle tcW gridSpan hMerge vMerge tcBorders shd noWrap tcMar textDirection tcFitText vAlign "
          "hideMark headers cellIns cellDel cellMerge tcPrChange");
    CHECK(namesOf(cellBorderRules()) == "top start left bottom end right insideH insideV tl2br tr2bl");
    CHECK(namesOf(cellMarginRules()) == "top start left bottom end right");
    CHECK(namesOf(sectionRules()) ==
          "headerReference footerReference footnotePr endnotePr type pgSz pgMar paperSrc pgBorders lnNumType "
          "pgNumType cols formProt vAlign noEndnote titlePg textDirection bidi rtlGutter docGrid "
          "printerSettings sectPrChange");
    CHECK(namesOf(styleRules()) ==
          "name aliases basedOn next link autoRedefine hidden uiPriority semiHidden unhideWhenUsed qFormat "
          "locked personal personalCompose personalReply rsid pPr rPr tblPr trPr tcPr tblStylePr");
    CHECK(namesOf(levelRules()) ==
          "start numFmt lvlRestart pStyle isLgl suff lvlText lvlPicBulletId legacy lvlJc pPr rPr");
    CHECK(namesOf(abstractRules()) == "nsid multiLevelType tmpl name styleLink numStyleLink lvl");
}
