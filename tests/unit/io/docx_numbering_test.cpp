#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace de;
using namespace de::test;

namespace {

ImportResult withLists(std::string_view inside, std::string_view body = "<w:p/>") {
    return read(docx(body, {numbering(inside)}));
}
std::string inList(int id) {
    return "<w:p><w:pPr><w:numPr><w:numId w:val=\"" + std::to_string(id) + "\"/></w:numPr></w:pPr></w:p>";
}

} // namespace

TEST_CASE("docx: list definitions are read") {
    const ImportResult result = withLists(
        "<w:numPicBullet w:numPicBulletId=\"0\"/>"
        "<w:abstractNum w:abstractNumId=\"0\"><w:nsid w:val=\"FF\"/><w:multiLevelType w:val=\"multilevel\"/>"
        "<w:styleLink w:val=\"L\"/><w:numStyleLink w:val=\"M\"/>"
        "<w:lvl w:ilvl=\"0\" w:tplc=\"04\"><w:start w:val=\"3\"/><w:numFmt w:val=\"lowerRoman\"/>"
        "<w:lvlRestart w:val=\"0\"/><w:pStyle w:val=\"H\"/><w:isLgl/><w:suff w:val=\"space\"/>"
        "<w:lvlText w:val=\"%1.\"/><w:lvlJc w:val=\"right\"/><w:pPr><w:ind w:left=\"720\"/></w:pPr>"
        "<w:rPr><w:b/></w:rPr></w:lvl><w:lvl w:ilvl=\"8\"><w:numFmt "
        "w:val=\"chicago\"/></w:lvl></w:abstractNum>"
        "<w:num w:numId=\"4\"><w:abstractNumId w:val=\"0\"/><w:lvlOverride w:ilvl=\"0\"><w:startOverride "
        "w:val=\"7\"/></w:lvlOverride><w:lvlOverride w:ilvl=\"1\"><w:lvl w:ilvl=\"1\"><w:lvlText "
        "w:val=\"x\"/>"
        "</w:lvl></w:lvlOverride></w:num>",
        inList(4));
    const Numbering& read = *result.document.numbering;
    CHECK(keptIn(read.unknown) == Lines{"<w:numPicBullet w:numPicBulletId=\"0\"/>"});
    REQUIRE(read.abstracts.size() == 1);
    const AbstractNumbering& definition = read.abstracts[0];
    CHECK(definition.id == AbstractNumId{0});
    CHECK(definition.styleLink == "L");
    CHECK(definition.numStyleLink == "M");
    CHECK(keptIn(definition.unknown) ==
          Lines{"<w:nsid w:val=\"FF\"/>", "<w:multiLevelType w:val=\"multilevel\"/>"});
    REQUIRE(definition.levels.size() == 2);

    NumberingLevel wanted;
    wanted.format = NumberFormat::LowerRoman;
    wanted.text = u"%1.";
    wanted.start = 3;
    wanted.restartAfter = 0;
    wanted.legal = true;
    wanted.suffix = LabelSuffix::Space;
    wanted.alignment = Alignment::End;
    wanted.paragraphStyle = "H";
    wanted.paragraph = ref(only(&ParagraphProps::indentStart, fromTwips(720)));
    wanted.run = ref(bold());
    wanted.unknown = definition.levels[0].unknown;
    CHECK(definition.levels[0] == wanted);
    CHECK(keptIn(wanted.unknown) == Lines{" w:tplc=04"});
    CHECK(definition.levels[1].level == 8);
    CHECK(definition.levels[1].format == NumberFormat::Decimal);

    REQUIRE(read.instances.size() == 1);
    CHECK(read.instances[0].id == NumId{4});
    REQUIRE(read.instances[0].overrides.size() == 2);
    CHECK(read.instances[0].overrides[0].start == 7U);
    CHECK(read.instances[0].overrides[1].level == 1);
    CHECK(read.instances[0].overrides[1].definition.value_or(NumberingLevel{}).text == u"x");
    CHECK(paragraphAt(result, 0).props->numbering == NumId{4});
    CHECK(linesOf(result.report) == Lines{"Approximated UnsupportedValue w:numFmt val=chicago"});
}

TEST_CASE("docx: a list without a definition is no list, and zero is an ordinary way to say that") {
    const ImportResult result = withLists("<w:num w:numId=\"5\"><w:abstractNumId w:val=\"9\"/></w:num>",
                                          inList(0) + inList(3) + inList(5));
    for (std::size_t i = 0; i < 3; ++i)
        CHECK(paragraphAt(result, i).props->numbering == NumId{0});
    CHECK(result.document.numbering->instances.empty());
    CHECK(keptIn(result.document.numbering->unknown).size() == 1);
    CHECK(linesOf(result.report) == Lines{"Approximated MissingTarget w:num 5",
                                          "Approximated MissingTarget w:numId 3",
                                          "Approximated MissingTarget w:numId 5"});
    CHECK(paragraphAt(read(docx(inList(1))), 0).props->numbering == NumId{0}); // no part at all
}

TEST_CASE("docx: of two definitions, lists or levels with one ID the first is kept") {
    const std::string abstract =
        "<w:abstractNum w:abstractNumId=\"1\"><w:lvl w:ilvl=\"0\"/><w:lvl w:ilvl=\"0\"/></w:abstractNum>";
    const std::string list = "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"1\"/></w:num>";
    const ImportResult result = withLists(abstract + abstract + list + list);
    CHECK(result.document.numbering->abstracts.size() == 1);
    CHECK(result.document.numbering->abstracts[0].levels.size() == 1);
    CHECK(result.document.numbering->instances.size() == 1);
    CHECK(linesOf(result.report) == Lines{"Approximated Repeated w:lvl 0",
                                          "Approximated Repeated w:abstractNum 1",
                                          "Approximated Repeated w:num 1"});
}

TEST_CASE("docx: definitions with IDs that cannot be used are kept as they are") {
    const ImportResult result = withLists(
        "<w:abstractNum/><w:abstractNum w:abstractNumId=\"-1\"/><w:abstractNum w:abstractNumId=\"0\">"
        "<w:lvl/><w:lvl w:ilvl=\"9\"/></w:abstractNum><w:num/><w:num w:numId=\"0\">"
        "<w:abstractNumId w:val=\"0\"/></w:num><w:num w:numId=\"99999999999999999999\"/>");
    CHECK(result.document.numbering->abstracts.size() == 1);
    CHECK(result.document.numbering->abstracts[0].levels.empty());
    CHECK(keptIn(result.document.numbering->abstracts[0].unknown).size() == 2);
    CHECK(result.document.numbering->instances.empty());
    CHECK(keptIn(result.document.numbering->unknown).size() == 5);
}

TEST_CASE("docx: styles may name lists") {
    const ImportResult result = read(docx(
        "<w:p/>",
        {styles(
             "<w:style w:styleId=\"A\"><w:pPr><w:numPr><w:numId w:val=\"1\"/></w:numPr></w:pPr></w:style>"
             "<w:style w:styleId=\"B\"><w:pPr><w:numPr><w:numId w:val=\"2\"/></w:numPr></w:pPr></w:style>"),
         numbering("<w:abstractNum w:abstractNumId=\"0\"/><w:num w:numId=\"1\"><w:abstractNumId "
                   "w:val=\"0\"/></w:num>")}));
    CHECK(result.document.styles->find("A")->paragraph->numbering == NumId{1});
    CHECK(result.document.styles->find("B")->paragraph->numbering == NumId{0});
}

TEST_CASE("docx: a property that has an alternative for older programs is read from that, and all is kept") {
    const std::string alternative =
        "<mc:AlternateContent><mc:Choice Requires=\"w14\"><w:numFmt w:val=\"custom\" w:format=\"001, "
        "002\"/></mc:Choice><mc:Fallback><w:numFmt w:val=\"decimalZero\" x:a=\"1\"/></mc:Fallback>"
        "</mc:AlternateContent>";
    const ImportResult result = read(
        docx("<w:p/>",
             {numbering("<w:abstractNum w:abstractNumId=\"0\"><w:lvl w:ilvl=\"0\"><w:start w:val=\"1\"/>" +
                        alternative + "</w:lvl></w:abstractNum>")}));
    const NumberingLevel& level = result.document.numbering->abstracts.at(0).levels.at(0);
    CHECK(level.format == NumberFormat::DecimalZero);
    CHECK(keptIn(level.unknown) == Lines{"<w:numFmt>" + alternative + "</w:numFmt>"});
    CHECK(linesOf(result.report) == Lines{"Approximated UnsupportedValue w:numFmt mc:AlternateContent"});
}

TEST_CASE("docx: an alternative without anything that we know is kept as it is") {
    const std::string alternative = "<mc:AlternateContent><mc:Choice Requires=\"x\"/><mc:Fallback><x:a/>"
                                    "</mc:Fallback></mc:AlternateContent>";
    const ImportResult result = read(docx("<w:p><w:pPr>" + alternative + "</w:pPr></w:p>"));
    CHECK(keptIn(paragraphAt(result, 0).props->unknown) == Lines{alternative});
}

TEST_CASE("docx: a level that does not say where it starts starts at zero") {
    const ImportResult result = read(
        docx("<w:p/>",
             {numbering("<w:numPicBullet w:numPicBulletId=\"0\"/><w:numPicBullet w:numPicBulletId=\"1\"/>"
                        "<w:abstractNum w:abstractNumId=\"0\"><w:lvl w:ilvl=\"0\"/></w:abstractNum>")}));
    CHECK(result.document.numbering->abstracts.at(0).levels.at(0).start == 0U);
    CHECK(result.document.numbering->unknown.elements.size() == 2);
    CHECK(result.report.items.empty());
}
