#include "io/docx/property_rules.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"
#include "property/start_document.h"
#include "support/docx.h"
#include "support/docx_law.h"
#include "support/docx_out.h"
#include "support/full_docx.h"
#include "support/rich_docx.h"

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

template <class P> std::string namesOf(std::span<const ChildRule<P>> rules) {
    std::string result;
    for (const ChildRule<P>& rule : rules)
        result.append(result.empty() ? "" : " ").append(rule.name);
    return result;
}

// Written out from the schema (ISO/IEC 29500-4, wml.xsd), not from the tables: Word calls a file damaged
// whose elements are in another order.
const std::map<std::string_view, std::string_view> schema{
    {"pPr",
     "pStyle keepNext keepLines pageBreakBefore framePr widowControl numPr suppressLineNumbers pBdr shd "
     "tabs suppressAutoHyphens kinsoku wordWrap overflowPunct topLinePunct autoSpaceDE autoSpaceDN bidi "
     "adjustRightInd snapToGrid spacing ind contextualSpacing mirrorIndents suppressOverlap jc "
     "textDirection textAlignment textboxTightWrap outlineLvl divId cnfStyle rPr sectPr pPrChange"},
    {"rPr",
     "ins del moveFrom moveTo rStyle rFonts b bCs i iCs caps smallCaps strike dstrike outline shadow "
     "emboss imprint noProof snapToGrid vanish webHidden color spacing w kern position sz szCs highlight "
     "u effect bdr shd fitText vertAlign rtl cs em lang eastAsianLayout specVanish oMath rPrChange"},
    {"numPr", "ilvl numId numberingChange ins"},
    {"pBdr", "top left bottom right between bar"},
    {"tblPr", "tblStyle tblpPr tblOverlap bidiVisual tblStyleRowBandSize tblStyleColBandSize tblW jc "
              "tblCellSpacing tblInd tblBorders shd tblLayout tblCellMar tblLook tblCaption tblDescription "
              "tblPrChange"},
    {"tblBorders", "top start left bottom end right insideH insideV"},
    {"tblCellMar", "top start left bottom end right"},
    {"trPr", "cnfStyle divId gridBefore gridAfter wBefore wAfter cantSplit trHeight "
             "tblHeader tblCellSpacing jc hidden ins del trPrChange"},
    {"tcPr", "cnfStyle tcW gridSpan hMerge vMerge tcBorders shd noWrap tcMar textDirection tcFitText vAlign "
             "hideMark headers cellIns cellDel cellMerge tcPrChange"},
    {"tcBorders", "top start left bottom end right insideH insideV tl2br tr2bl"},
    {"tcMar", "top start left bottom end right"},
    {"sectPr",
     "headerReference footerReference footnotePr endnotePr type pgSz pgMar paperSrc pgBorders lnNumType "
     "pgNumType cols formProt vAlign noEndnote titlePg textDirection bidi rtlGutter docGrid "
     "printerSettings sectPrChange"},
    {"style",
     "name aliases basedOn next link autoRedefine hidden uiPriority semiHidden unhideWhenUsed qFormat "
     "locked personal personalCompose personalReply rsid pPr rPr tblPr trPr tcPr tblStylePr"},
    {"lvl", "start numFmt lvlRestart pStyle isLgl suff lvlText lvlPicBulletId legacy lvlJc pPr rPr"},
    {"abstractNum", "nsid multiLevelType tmpl name styleLink numStyleLink lvl"},
    // The writer has no table for these.
    {"tbl", "tblPr tblGrid tr"},
    {"tr", "tblPrEx trPr tc"},
    {"tblStylePr", "pPr rPr tblPr trPr tcPr"},
    {"num", "abstractNumId lvlOverride"},
    {"lvlOverride", "startOverride lvl"},
    {"styles", "docDefaults latentStyles style"},
    {"docDefaults", "rPrDefault pPrDefault"},
    {"numbering", "numPicBullet abstractNum num numIdMacAtCleanup"},
    {"sdt", "sdtPr sdtEndPr sdtContent"},
    {"document", "background body"},
    {"settings", "zoom trackRevisions defaultTabStop evenAndOddHeaders characterSpacingControl footnotePr "
                 "endnotePr compat rsids"},
    {"anchor", "simplePos positionH positionV extent effectExtent wrapNone wrapSquare wrapTight wrapThrough "
               "wrapTopAndBottom docPr cNvGraphicFramePr graphic"},
    {"inline", "extent effectExtent docPr cNvGraphicFramePr graphic"}};

// The first element whose children are in another order, or have one that the schema does not have there.
// What may stand anywhere among them does not count.
std::string wrongOrder(const XmlElement& root) {
    std::string wrong;
    forEachElement(root, [&](const XmlElement& element) {
        const auto known = schema.find(element.localName());
        const bool isOurs = element.namespaceUri() == wordUri || element.namespaceUri() == placeUri;
        if (known == schema.end() || !isOurs || !wrong.empty())
            return wrong.empty();
        std::vector<std::string> names;
        std::istringstream list{std::string(known->second)};
        for (std::string name; list >> name;)
            names.push_back(name);
        std::size_t last = 0;
        for (XmlElement child = element.firstChild(); child; child = child.next()) {
            const std::string name(child.localName());
            const bool isAnywhere = child.namespaceUri() != element.namespaceUri() || name == "sdt" ||
                                    name.starts_with("bookmark");
            const auto place = static_cast<std::size_t>(std::ranges::find(names, name) - names.begin());
            if (isAnywhere && name != "graphic")
                continue;
            if (place < last || place == names.size())
                wrong = std::string(element.localName()) + "/" + name + " in " + element.xml().substr(0, 500);
            last = place;
        }
        return wrong.empty();
    });
    return wrong;
}

} // namespace

TEST_CASE("docx: the tables of the elements are in the order of the schema") {
    CHECK(namesOf(paragraphRules()) == schema.at("pPr"));
    CHECK(namesOf(runRules()) == schema.at("rPr"));
    CHECK(namesOf(paragraphNumberRules()) == schema.at("numPr"));
    CHECK(namesOf(paragraphBorderRules()) == schema.at("pBdr"));
    CHECK(namesOf(tableRules()) == schema.at("tblPr"));
    CHECK(namesOf(tableBorderRules()) == schema.at("tblBorders"));
    CHECK(namesOf(tableMarginRules()) == schema.at("tblCellMar"));
    CHECK(namesOf(rowRules()) == schema.at("trPr"));
    CHECK(namesOf(cellRules()) == schema.at("tcPr"));
    CHECK(namesOf(cellBorderRules()) == schema.at("tcBorders"));
    CHECK(namesOf(cellMarginRules()) == schema.at("tcMar"));
    CHECK(namesOf(sectionRules()) == schema.at("sectPr"));
    CHECK(namesOf(styleRules()) == schema.at("style"));
    CHECK(namesOf(levelRules()) == schema.at("lvl"));
    CHECK(namesOf(abstractRules()) == schema.at("abstractNum"));
}

TEST_CASE("docx writer: the elements in a file are in the order of the schema") {
    const auto check = [](const Document& document) {
        const OpcPackage package = packageOf(write(document).file);
        for (const auto& [key, part] : package.parts()) {
            CAPTURE(key);
            const auto xml = part.contentType.ends_with("+xml") ? OpcPackage::xmlOf(part, Limits())
                                                                : Result<XmlDocument>(cancelledError());
            if (xml)
                CHECK(wrongOrder(xml.value().root()) == "");
        }
    };
    check(read(zipOf(fullDocx())).document);
    for (std::uint32_t seed = 0; seed < 20; ++seed)
        check(docx_law::savable(property::startDocumentWithSections(seed)));
}
