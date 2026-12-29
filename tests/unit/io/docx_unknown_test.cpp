#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <variant>

using namespace de;
using namespace de::test;

namespace {

std::string xmlOf(const AnchorRecord& record) { return record.payload->xml->xml; }

Lines reportOf(std::string_view body) { return linesOf(read(docx(body)).report); }
std::string shown(std::string_view name) { return "Preserved NotShown w:" + std::string(name); }

} // namespace

TEST_CASE("docx: an unknown block, element in a paragraph and element in a run stay in their places") {
    const ImportResult result = read(docx("<w:p/><x:block a=\"1\"><x:in/></x:block>"
                                          "<w:p><w:r><w:t>a</w:t><x:run/><w:t>b</w:t></w:r><x:para/></w:p>"));
    REQUIRE(body(result.document).size() == 3);
    CHECK(get<OpaqueBlock>(body(result.document), 1).xml->xml == "<x:block a=\"1\"><x:in/></x:block>");
    CHECK(get<OpaqueBlock>(body(result.document), 1).xml->namespaces ==
          std::vector<NamespaceBinding>{{"x", "urn:x"}});
    const Paragraph& paragraph = paragraphAt(result, 2);
    CHECK(paragraph.text == u"a\uFFFCb\uFFFC");
    // Marked, as it could be in a run as well.
    CHECK(opaqueAt(paragraph, 0).xml == "<x:run/>");
    CHECK(opaqueAt(paragraph, 1).xml == "<w:kept><x:para/></w:kept>");
    CHECK(linesOf(result.report) == Lines{"Preserved UnknownElement x:block",
                                          "Preserved UnknownElement x:run",
                                          "Preserved UnknownElement x:para"});
    CHECK(result.report.items[1].first == Position{paragraph.id, 1});
}

TEST_CASE("docx: unknown content has a name for the user and its text") {
    const ImportResult result = read(docx(
        "<w:p><m:oMath><m:r><m:t>x=1</m:t></m:r></m:oMath>"
        "<w:r><mc:AlternateContent><mc:Choice Requires=\"x\"><w:drawing><x:wsp><w:p><w:r><w:t>in "
        "a\xEF\xBF\xBC</w:t></w:r></w:p><w:p><w:r><w:t>box</w:t></w:r></w:p></x:wsp></w:drawing></mc:Choice>"
        "<mc:Fallback><w:pict><w:t>again</w:t></w:pict></mc:Fallback></mc:AlternateContent></w:r></w:p>"));
    const Paragraph& paragraph = paragraphAt(result, 0);
    CHECK(opaqueAt(paragraph, 0).label == u"Equation");
    CHECK(opaqueAt(paragraph, 0).plainText == u"x=1");
    CHECK(opaqueAt(paragraph, 1).label == u"Shape");
    CHECK(opaqueAt(paragraph, 1).plainText == u"in a\uFFFD box");
    CHECK(opaqueAt(paragraph, 1).xml.find("\xEF\xBF\xBC") == std::string::npos);
}

TEST_CASE("docx: relationships of unknown content are resolved in the part that it is in") {
    const std::string external =
        relationshipTo("rId2", "hyperlink", "http://example.org/?a&amp;b") + " TargetMode=\"External\"";
    const ImportResult result =
        read(docx("<w:p><w:r><x:a r:id=\"rId1\"><x:b r:link=\"rId2\" r:id=\"gone\"/></x:a></w:r></w:p>", {},
                  {relationshipTo("rId1", "chart", "charts/chart1.xml"), external}));
    const auto& found = opaqueAt(paragraphAt(result, 0), 0).relationships;
    const std::string types(officeRelationships);
    CHECK(found == std::vector<RelationshipRef>{
                       {"r:id", "rId1", types + "chart", "/word/charts/chart1.xml", false},
                       {"r:link", "rId2", types + "hyperlink", "http://example.org/?a&b", true},
                       {"r:id", "gone", "", "", false}});
}

TEST_CASE("docx: of two relationships with one ID the first counts") {
    const ImportResult result =
        read(docx("<w:p><w:r><x:a r:id=\"rId1\"/></w:r></w:p>", {},
                  {relationshipTo("rId1", "chart", "a.xml"), relationshipTo("rId1", "chart", "b.xml")}));
    CHECK(opaqueAt(paragraphAt(result, 0), 0).relationships.at(0).target == "/word/a.xml");
    CHECK(linesOf(result.report) ==
          Lines{"Approximated Repeated Relationship rId1", "Preserved UnknownElement x:a"});
}

TEST_CASE("docx: content controls around blocks keep what is in them editable") {
    const ImportResult result = read(docx(
        "<w:sdt><w:sdtPr><w:id w:val=\"7\"/></w:sdtPr><w:sdtContent><w:p><w:r><w:t>in</w:t></w:r></w:p>"
        "<w:customXml w:element=\"e\"><w:customXmlPr/><w:p/></w:customXml></w:sdtContent></w:sdt><w:p/>"));
    const Wrapper& outer = get<Wrapper>(body(result.document), 0);
    CHECK(outer.shell->xml == "<w:sdt><w:sdtPr><w:id w:val=\"7\"/></w:sdtPr><w:sdtContent/></w:sdt>");
    REQUIRE(outer.children.size() == 2);
    CHECK(get<Paragraph>(outer.children, 0).text == u"in");
    const Wrapper& inner = get<Wrapper>(outer.children, 1);
    CHECK(inner.shell->xml == "<w:customXml w:element=\"e\"><w:customXmlPr/></w:customXml>");
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: wrappers in a paragraph keep what is in them editable") {
    const ImportResult result =
        read(docx("<w:p><w:r><w:t>a</w:t></w:r><w:smartTag w:uri=\"b\"><w:sdt><w:sdtPr/><w:sdtContent>"
                  "<w:r><w:t>link</w:t></w:r></w:sdtContent></w:sdt></w:smartTag><w:smartTag/></w:p>"));
    const BlockId id = paragraphAt(result, 0).id;
    CHECK(paragraphAt(result, 0).text == u"alink");
    REQUIRE(result.document.anchors->size() == 3);
    const AnchorRecord outer = result.document.anchors->at(0);
    const AnchorRecord inner = result.document.anchors->at(1);
    CHECK(outer.anchor == Anchor{{1}, AnchorKind::InlineWrapper, {id, 1}, {id, 5}});
    CHECK(inner.anchor == Anchor{{2}, AnchorKind::InlineWrapper, {id, 1}, {id, 5}});
    CHECK(xmlOf(outer) == "<w:smartTag w:uri=\"b\"/>");
    CHECK(xmlOf(inner) == "<w:sdt><w:sdtPr/><w:sdtContent/></w:sdt>");
    CHECK(result.document.anchors->at(2).anchor.start == Position{id, 5});
}

TEST_CASE("docx: unknown pairs of markers are ranges that keep both") {
    const ImportResult result =
        read(docx("<w:permStart w:id=\"1\" w:edGrp=\"everyone\"/><w:p><w:r><w:t>ab</w:t></w:r>"
                  "<w:bookmarkStart w:id=\"1\"/><w:permEnd w:id=\"1\"/></w:p><w:p/>"
                  "<w:bookmarkEnd w:id=\"1\"/>"));
    REQUIRE(result.document.anchors->size() == 2);
    const BlockId first = paragraphAt(result, 0).id;
    const AnchorRecord permission = result.document.anchors->at(0);
    CHECK(permission.anchor == Anchor{{1}, AnchorKind::OpaqueRange, {first, 0}, {first, 2}});
    CHECK(xmlOf(permission) == "<w:permStart w:id=\"1\" w:edGrp=\"everyone\"/>");
    CHECK(keptIn(permission.payload->unknown) == Lines{"<w:permEnd w:id=\"1\"/>"});
    const AnchorRecord bookmark = result.document.anchors->at(1);
    CHECK(bookmark.anchor.start == Position{first, 2});
    CHECK(bookmark.anchor.end == Position{paragraphAt(result, 1).id, 0});
}

TEST_CASE("docx: bookmarks have a name and a range, and keep what we do not know") {
    const ImportResult result = read(
        docx("<w:p><w:r><w:t>a</w:t></w:r><w:bookmarkStart w:id=\"3\" w:name=\"_Toc1\" w:colFirst=\"1\"/>"
             "<w:r><w:t>b</w:t></w:r></w:p><w:p><w:bookmarkEnd w:id=\"3\" x:e=\"2\"/>"
             "<w:bookmarkStart w:id=\"4\" w:name=\"open\"/></w:p>"));
    REQUIRE(result.document.anchors->size() == 2);
    const AnchorRecord bookmark = result.document.anchors->at(0);
    CHECK(bookmark.anchor ==
          Anchor{{1}, AnchorKind::Bookmark, {paragraphAt(result, 0).id, 1}, {paragraphAt(result, 1).id, 0}});
    CHECK(bookmark.payload->name == u"_Toc1");
    CHECK(bookmark.payload->xml == nullptr);
    CHECK(keptIn(bookmark.payload->unknown) == Lines{" w:colFirst=1", "w:bookmarkEnd x:e=2"});
    CHECK(result.document.anchors->at(1).anchor.kind == AnchorKind::OpaqueRange); // it has no end
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: of two bookmarks with one ID each has its name and an end") {
    const auto text = [](std::string_view t) { return "<w:r><w:t>" + std::string(t) + "</w:t></w:r>"; };
    const ImportResult result =
        read(docx("<w:p><w:bookmarkStart w:id=\"1\" w:name=\"a\"/>" + text("a") +
                  "<w:bookmarkStart w:id=\"1\" w:name=\"b\"/>" + text("b") + "<w:bookmarkEnd w:id=\"1\"/>" +
                  text("c") + "<w:bookmarkEnd w:id=\"1\"/></w:p>"));
    REQUIRE(result.document.anchors->size() == 2);
    const BlockId block = paragraphAt(result, 0).id;
    CHECK(result.document.anchors->at(0).anchor == Anchor{{1}, AnchorKind::Bookmark, {block, 0}, {block, 2}});
    CHECK(result.document.anchors->at(1).anchor == Anchor{{2}, AnchorKind::Bookmark, {block, 1}, {block, 3}});
    CHECK(result.document.anchors->at(1).payload->name == u"b");
}

TEST_CASE("docx: a marker without its partner stays at its place") {
    const ImportResult result =
        read(docx("<w:p><w:r><w:t>a</w:t></w:r><w:permEnd w:id=\"5\"/><w:permStart w:id=\"5\"/>"
                  "<w:permStart w:id=\"5\"/><w:r><w:t>b</w:t></w:r></w:p>"));
    REQUIRE(result.document.anchors->size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        const AnchorRecord record = result.document.anchors->at(i);
        CHECK(record.anchor.start == Position{paragraphAt(result, 0).id, 1});
        CHECK(record.anchor.end == record.anchor.start);
        CHECK(xmlOf(record) == (i == 0 ? "<w:permEnd w:id=\"5\"/>" : "<w:permStart w:id=\"5\"/>"));
        CHECK(record.payload->unknown.elements.empty());
    }
}

TEST_CASE("docx: attributes that have no place are reported") {
    CHECK(reportOf("<w:p x:a=\"1\"><w:r x:b=\"2\"><w:t x:c=\"3\">t</w:t><w:tab x:d=\"4\"/>"
                   "<w:br w:type=\"page\" x:e=\"5\"/></w:r></w:p>") ==
          Lines{"Lost UnknownElement w:p x:a", "Lost UnknownElement w:r x:b", "Lost UnknownElement w:t x:c",
                "Lost UnknownElement w:tab x:d", "Lost UnknownElement w:br x:e"});
    CHECK(reportOf("<w:p><w:r><w:t>a<x:y/>b</w:t><w:cr><x:z/></w:cr></w:r></w:p>") ==
          Lines{"Lost UnknownElement x:y", "Lost UnknownElement x:z"});
    CHECK(reportOf("<w:p><w:r><w:br w:clear=\"all\"/></w:r></w:p>") ==
          Lines{"Lost UnsupportedValue w:br all"});
}

TEST_CASE("docx: what is kept but does not show as it should is reported, what is harmless is not") {
    const auto run = [](std::string_view props) {
        return reportOf("<w:p><w:r><w:rPr>" + std::string(props) + "</w:rPr><w:t>a</w:t></w:r></w:p>");
    };
    CHECK(run("<w:outline/><w:em w:val=\"dot\"/><w:bdr w:val=\"single\"/><w:effect w:val=\"lights\"/>") ==
          Lines{shown("outline"), shown("em"), shown("bdr"), shown("effect")});
    CHECK(run("<w:outline w:val=\"0\"/><w:em w:val=\"none\"/><w:bdr w:val=\"nil\"/><w:webHidden/>").empty());
    CHECK(reportOf(
              "<w:p><w:pPr><w:framePr/><w:textDirection w:val=\"tbRl\"/><w:divId w:val=\"1\"/><w:cnfStyle/>"
              "</w:pPr></w:p>") == Lines{shown("framePr"), shown("textDirection")});
    CHECK(
        reportOf(
            "<w:tbl><w:tblPr><w:tblpPr/></w:tblPr><w:tblGrid><w:gridCol/></w:tblGrid><w:tr><w:tblPrEx/><w:tc>"
            "<w:tcPr><w:tcBorders><w:tl2br w:val=\"single\"/><w:tr2bl w:val=\"nil\"/></w:tcBorders>"
            "<w:textDirection w:val=\"btLr\"/></w:tcPr><w:p/></w:tc></w:tr></w:tbl><w:p/><w:sectPr>"
            "<w:pgBorders/><w:lnNumType/><w:vAlign w:val=\"center\"/></w:sectPr>") ==
        Lines{shown("tblpPr"), shown("tblPrEx"), shown("tl2br"), shown("textDirection"), shown("pgBorders"),
              shown("lnNumType"), shown("vAlign")});
    CHECK(linesOf(read(docx("<w:p/>", {settings("<w:mirrorMargins/>"),
                                       numbering("<w:abstractNum w:abstractNumId=\"1\"><w:lvl w:ilvl=\"0\">"
                                                 "<w:lvlPicBulletId w:val=\"0\"/></w:lvl></w:abstractNum>")}))
                      .report) == Lines{shown("mirrorMargins"), shown("lvlPicBulletId")});
}

TEST_CASE("docx: a file that asks for tracking or protection says so when it is opened") {
    const auto reportWith = [](const std::string& inside) {
        return linesOf(read(docx("<w:p/>", {settings(inside)})).report);
    };
    CHECK(reportWith("<w:trackRevisions/>") == Lines{shown("trackRevisions")});
    CHECK(reportWith("<w:trackRevisions w:val=\"0\"/>").empty());
    const Lines isProtected{shown("documentProtection")};
    CHECK(reportWith("<w:documentProtection w:edit=\"readOnly\" w:enforcement=\"1\"/>") == isProtected);
    CHECK(reportWith("<w:documentProtection w:edit=\"forms\" w:enforcement=\"true\"/>") == isProtected);
    CHECK(reportWith("<w:documentProtection w:formatting=\"1\" w:enforcement=\"1\"/>") == isProtected);
    CHECK(reportWith("<w:documentProtection w:edit=\"readOnly\" w:enforcement=\"0\"/>").empty());
    CHECK(reportWith("<w:documentProtection w:edit=\"readOnly\"/>").empty());
    CHECK(reportWith("<w:documentProtection w:edit=\"none\" w:enforcement=\"1\"/>").empty());
    CHECK(reportWith("<w:documentProtection w:edit=\"x\" w:enforcement=\"what\"/>").empty());

    const auto control = [](const std::string& lock, const std::string& inside) {
        return "<w:sdt><w:sdtPr>" + lock + "</w:sdtPr><w:sdtContent>" + inside + "</w:sdtContent></w:sdt>";
    };
    const std::string run = "<w:r><w:t>x</w:t></w:r>";
    const std::string locked = "<w:lock w:val=\"sdtContentLocked\"/>";
    CHECK(reportOf(control(locked, "<w:p>" + control("<w:lock w:val=\"contentLocked\"/>", run) +
                                       control("<w:lock w:val=\"sdtLocked\"/>", run) +
                                       control("<w:lock w:val=\"unlocked\"/>", run) + "</w:p>")) ==
          Lines{shown("lock") + " (3)"});
}

TEST_CASE("docx: what pages do not show yet is told once for each kind") {
    const std::string by = " w:id=\"1\" w:author=\"A\"";
    const std::string text = "<w:r><w:t>x</w:t></w:r>";
    // Changes of text show as such.
    const std::string ofText = "<w:p><w:ins" + by + ">" + text + "</w:ins><w:del" + by +
                               "><w:r><w:delText>y</w:delText></w:r></w:del></w:p>";
    CHECK(reportOf(ofText).empty());
    const std::string others =
        "<w:p><w:pPr><w:rPr><w:ins" + by + "/></w:rPr><w:pPrChange" + by +
        "><w:pPr/></w:pPrChange></w:pPr><w:r><w:rPr><w:b/><w:rPrChange" + by +
        "><w:rPr/></w:rPrChange></w:rPr><w:t>x</w:t></w:r></w:p>"
        "<w:tbl><w:tblPr><w:tblPrChange" +
        by + "><w:tblPr/></w:tblPrChange></w:tblPr><w:tblGrid><w:gridCol/></w:tblGrid><w:tr><w:trPr><w:ins" +
        by + "/></w:trPr><w:tc><w:tcPr><w:cellIns" + by +
        "/></w:tcPr><w:p/></w:tc></w:tr></w:tbl><w:p/><w:sectPr><w:sectPrChange" + by +
        "><w:sectPr/></w:sectPrChange></w:sectPr>";
    CHECK(reportOf(others) == Lines{shown("rPrChange") + " (7)"});

    // How the first section starts makes no difference.
    const std::string continuous = "<w:type w:val=\"continuous\"/>";
    const auto section = [](const std::string& inside) {
        return "<w:p><w:pPr><w:sectPr>" + inside + "</w:sectPr></w:pPr></w:p>";
    };
    const std::string one = "<w:p/><w:sectPr>" + continuous + "<w:cols w:num=\"1\"/></w:sectPr>";
    CHECK(reportOf(one).empty());
    const std::string several = section(continuous + "<w:cols w:num=\"2\"/>") +
                                section("<w:type w:val=\"nextPage\"/>") +
                                section("<w:type w:val=\"oddPage\"/>") + "<w:p/><w:sectPr>" + continuous +
                                "<w:cols w:num=\"3\"/></w:sectPr>";
    CHECK(reportOf(several) == Lines{shown("cols") + " (2)", shown("type") + " (2)"});

    const auto note = [](const std::string& id) {
        return "<w:footnote w:id=\"" + id + "\"><w:p/></w:footnote>";
    };
    const auto mention = [](const std::string& id) {
        return "<w:r><w:footnoteReference w:id=\"" + id + "\"/></w:r>";
    };
    CHECK(linesOf(read(docx("<w:p>" + mention("1") + mention("2") + "</w:p>", {notes(note("1") + note("2"))}))
                      .report) == Lines{shown("footnote") + " (2)"});
}
