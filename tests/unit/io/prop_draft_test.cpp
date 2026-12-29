#include "io/docx/prop_writing.h"
#include "io/docx/property_rules.h"
#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// What stands in <w:x> after it was read, changed and written.
template <class P, auto Rules>
std::string rewritten(std::string_view inside, const std::function<void(P&)>& edit = {},
                      LossReport* losses = nullptr, bool isNew = false) {
    const std::string start = R"(<w:x xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main")"
                              R"( xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006")"
                              R"( xmlns:q="urn:q">)";
    const OpcPackage package;
    const Limits limits;
    const CancelToken cancel;
    DocxReading reading{package, limits, cancel};
    ThemeFonts theme;
    theme.minor.latin = u"Aptos";
    reading.theme = theme;
    PartReading part(reading, Part{});
    const auto xml = parseXml(start + std::string(inside) + "</w:x>");
    REQUIRE(xml.ok());
    P props;
    PropElement all(xml.value().root(), part, props.unknown);
    all.children(Rules(), props);
    all.finish();
    if (edit)
        edit(props);

    LossReport report;
    PropWriting writing(theme, isNew, losses ? *losses : report);
    PropDraft draft(writing, "x", &placeIn<Rules>);
    writing.fill<P, Rules>(draft, props);
    XmlWriter out;
    out.start("w:x");
    out.attribute("xmlns:w", wordUri);
    out.attribute("xmlns:mc", compatibilityNamespace);
    out.attribute("xmlns:q", "urn:q");
    draft.writeChildren(out, [](const OpaqueXml& kept) { return kept.xml; });
    out.end();
    std::string text = out.finish();
    text.erase(0, text.find('>', text.find("<w:x")) + 1);
    return text.substr(0, text.rfind("</w:x>"));
}

constexpr auto paragraph = &rewritten<ParagraphProps, &paragraphRules>;
constexpr auto run = &rewritten<RunProps, &runRules>;

using P = ParagraphProps;
using R = RunProps;

} // namespace

TEST_CASE("docx writer: properties are written in the order of the schema with what was kept between them") {
    // CT_PPr, CT_PBdr and CT_RPr of ECMA-376 part 1, annex A.1.
    const std::string all =
        R"(<w:keepNext/><w:numPr><w:ilvl w:val="2"/><w:ins w:id="1"/></w:numPr>)"
        R"(<w:pBdr><w:top w:val="single" w:sz="4" w:space="1" w:color="FF0000" w:shadow="1"/>)"
        R"(<w:bar w:val="single"/></w:pBdr><w:tabs><w:tab w:val="left" w:pos="720"/>)"
        R"(<w:tab w:val="right" w:leader="dot" w:pos="1440" q:a="3"/></w:tabs>)"
        R"(<w:spacing w:before="120" w:line="360" w:lineRule="auto"/><w:ind w:left="720" w:hanging="360"/>)"
        R"(<w:jc w:val="both"/><w:textAlignment w:val="top"/><w:outlineLvl w:val="1"/><q:own/>)";
    CHECK(paragraph(all, {}, nullptr, false) == all);
    const std::string look = R"(<w:rFonts w:ascii="Aptos" w:asciiTheme="minorHAnsi" w:hint="eastAsia"/>)"
                             R"(<w:b/><w:i w:val="0"/><w:outline/><w:sz w:val="22"/>)"
                             R"(<w:u w:val="single" w:color="00FF00"/><w:shd w:val="pct15" w:fill="ABCDEF"/>)"
                             R"(<w:lang w:val="de-DE"/><q:glow q:r="1"/>)";
    CHECK(run(look, {}, nullptr, false) == look);
}

TEST_CASE("docx writer: a kept attribute that beats a value goes when that value is changed") {
    const auto indent = [](std::string_view attributes) {
        return "<w:ind " + std::string(attributes) + "/>";
    };
    const auto set = [](std::optional<Emu> P::* field) {
        return [field](P& props) { props.*field = fromTwips(100); };
    };
    struct Pair {
        std::string before, after;
        std::function<void(P&)> edit;
    };
    const std::vector<Pair> pairs{
        {indent(R"(w:left="480" w:right="20" w:leftChars="200")"), indent(R"(w:left="100" w:right="20")"),
         set(&P::indentStart)},
        {indent(R"(w:right="480" w:rightChars="200")"), indent(R"(w:right="100")"), set(&P::indentEnd)},
        {indent(R"(w:hanging="480" w:hangingChars="200")"), indent(R"(w:firstLine="100")"),
         set(&P::indentFirstLine)},
        {indent(R"(w:firstLine="480" w:firstLineChars="200")"), indent(R"(w:firstLine="100")"),
         set(&P::indentFirstLine)},
        {indent(R"(w:leftChars="200")"), indent(R"(w:left="100")"), set(&P::indentStart)},
        {R"(<w:spacing w:before="240" w:beforeLines="100"/>)", R"(<w:spacing w:before="100"/>)",
         set(&P::spaceBefore)},
        {R"(<w:spacing w:after="240" w:afterLines="100"/>)", R"(<w:spacing w:after="100"/>)",
         set(&P::spaceAfter)}};
    for (const Pair& pair : pairs) {
        CAPTURE(pair.before);
        CHECK(paragraph(pair.before, {}, nullptr, false) == pair.before);
        CHECK(paragraph(pair.before, pair.edit, nullptr, false) == pair.after);
    }
    CHECK(paragraph(
              R"(<w:spacing w:before="240" w:beforeAutospacing="1"/>)",
              [](P& props) { props.spaceBeforeAuto = false; }, nullptr,
              false) == R"(<w:spacing w:before="240" w:beforeAutospacing="0"/>)");
}

TEST_CASE("docx writer: colors and fonts of the theme go when the model has other ones") {
    const std::string color = R"(<w:color w:val="4472C4" w:themeColor="accent1" w:themeTint="99"/>)";
    CHECK(run(color, {}, nullptr, false) == color);
    CHECK(run(
              color, [](R& props) { props.color = Color{false, 0xFF}; }, nullptr, false) ==
          R"(<w:color w:val="0000FF"/>)");
    CHECK(run(color, [](R& props) { props.color.reset(); }, nullptr, false).empty());
    CHECK(run(
              R"(<w:color w:themeColor="accent1"/>)", [](R& props) { props.color = Color{false, 0xFF}; },
              nullptr, false) == R"(<w:color w:val="0000FF"/>)");
    CHECK(run(color, {}, nullptr, true) == R"(<w:color w:val="4472C4"/>)"); // pasted, and there is no theme
    // Without the color that the format requires, the one of the theme still stays.
    CHECK(run(R"(<w:color w:themeColor="accent1" w:themeTint="99"/>)", {}, nullptr, false) ==
          R"(<w:color w:themeColor="accent1" w:themeTint="99"/>)");
    CHECK(run(R"(<w:color w:themeColor="accent1"/>)", {}, nullptr, true).empty());

    const std::string shade =
        R"(<w:shd w:val="clear" w:color="auto" w:fill="DDDDDD" w:themeFill="text1" w:themeFillShade="80"/>)";
    CHECK(run(shade, {}, nullptr, false) ==
          R"(<w:shd w:val="clear" w:fill="DDDDDD" w:themeFill="text1" w:themeFillShade="80"/>)");
    CHECK(run(
              shade, [](R& props) { props.shading->fill = Color{false, 0xFF}; }, nullptr, false) ==
          R"(<w:shd w:val="clear" w:fill="0000FF"/>)");
    CHECK(run(shade, [](R& props) { props.shading.reset(); }, nullptr, false).empty());

    const std::string font = R"(<w:rFonts w:ascii="Aptos" w:asciiTheme="minorHAnsi"/>)";
    CHECK(run(
              font, [](R& props) { props.fontAscii = u"Arial"; }, nullptr, false) ==
          R"(<w:rFonts w:ascii="Arial"/>)");
}

TEST_CASE("docx writer: a value that has only a nearest one in the model stays until it is changed") {
    const std::string wavy = R"(<w:u w:val="dashLong"/>)";
    CHECK(run(wavy, {}, nullptr, false) == wavy);
    CHECK(run(
              wavy, [](R& props) { props.underline->style = UnderlineStyle::Double; }, nullptr, false) ==
          R"(<w:u w:val="double"/>)");
    const std::string other =
        R"(<mc:AlternateContent><mc:Choice Requires="q"><w:sz w:val="99"/></mc:Choice><mc:Fallback>)"
        R"(<w:sz w:val="22"/></mc:Fallback></mc:AlternateContent>)";
    CHECK(run(other, {}, nullptr, false) == other);
    CHECK(
        run(other, [](R& props) { props.size = fromPoints(20); }, nullptr, false) == R"(<w:sz w:val="40"/>)");
}

TEST_CASE("docx writer: attributes of a counted element are lost when their number changes") {
    const std::string tabs =
        R"(<w:tabs><w:tab w:val="left" w:pos="1" q:a="1"/><w:tab w:val="left" w:pos="2"/></w:tabs>)";
    LossReport report;
    CHECK(paragraph(
              tabs, [](P& props) { props.tabs->pop_back(); }, &report, false) ==
          R"(<w:tabs><w:tab w:val="left" w:pos="1"/></w:tabs>)");
    CHECK(linesOf(report) == Lines{"Lost UnknownElement w:tabs/w:tab[1 of 2] q:a"});
    CHECK(paragraph(tabs, {}, nullptr, false) == tabs);
}
