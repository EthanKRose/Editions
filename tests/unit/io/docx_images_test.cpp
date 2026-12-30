#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace de;
using namespace de::test;

namespace {

std::string graphic(std::string_view blip, std::string_view crop = "") {
    return "<a:graphic><a:graphicData "
           "uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><pic:pic>"
           "<pic:blipFill><a:blip " +
           std::string(blip) + "/>" + std::string(crop) +
           "</pic:blipFill></pic:pic></a:graphicData></a:graphic>";
}

std::string inlineDrawing(std::string_view blip, std::string_view more = "") {
    return "<w:drawing><wp:inline><wp:extent cx=\"914400\" cy=\"457200\"/><wp:docPr id=\"1\" name=\"n\" "
           "descr=\"A &amp; B\"/>" +
           graphic(blip, more) + "</wp:inline></w:drawing>";
}

ImportResult readDrawing(const std::string& drawing,
                         const std::vector<DocxPart>& parts = {media("i1", "PNG")},
                         std::vector<std::string> more = {}) {
    return read(docx("<w:p><w:r><w:t>a</w:t>" + drawing + "</w:r></w:p>", parts, std::move(more)));
}

const Image& imageOf(const ImportResult& result) {
    return *std::get<Ref<Image>>(paragraphAt(result, 0).objects.at(0));
}

Image floating(std::string_view attributes, std::string_view inside) {
    return imageOf(readDrawing("<w:drawing><wp:anchor " + std::string(attributes) + ">" +
                               std::string(inside) + "<wp:extent cx=\"1\" cy=\"2\"/>" +
                               graphic("r:embed=\"i1\"") + "</wp:anchor></w:drawing>"));
}

} // namespace

TEST_CASE("docx: a picture in the line") {
    const std::string drawing =
        inlineDrawing("r:embed=\"i1\"", "<a:srcRect l=\"10000\" t=\"-5\" r=\"2.5%\"/>");
    const ImportResult result = readDrawing(drawing);
    CHECK(paragraphAt(result, 0).text == u"a\uFFFC");
    const Image& image = imageOf(result);
    CHECK(image.blob == Blob({std::byte{'P'}, std::byte{'N'}, std::byte{'G'}}));
    CHECK(image.width == 914400);
    CHECK(image.height == 457200);
    CHECK(image.altText == u"A & B");
    CHECK(image.crop == Crop{10000, -5, 2500, 0});
    CHECK_FALSE(image.layout.has_value());
    REQUIRE(image.original != nullptr);
    CHECK(image.original->xml == drawing);
    CHECK(image.original->relationships.at(0).target == "/word/media/i1.png");
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: pictures with one part share its bytes") {
    const std::string drawing = inlineDrawing("r:embed=\"i1\"");
    const ImportResult result = readDrawing(drawing + drawing);
    const auto& objects = paragraphAt(result, 0).objects;
    CHECK(std::get<Ref<Image>>(objects.at(0))->blob.bytes().data() ==
          std::get<Ref<Image>>(objects.at(1))->blob.bytes().data());
}

TEST_CASE("docx: a floating picture") {
    const Image image =
        floating("distT=\"1\" distB=\"2\" distL=\"3\" distR=\"4\" relativeHeight=\"4294967295\" "
                 "behindDoc=\"0\" locked=\"1\" "
                 "layoutInCell=\"0\" allowOverlap=\"0\" simplePos=\"0\"",
                 "<wp:positionH relativeFrom=\"page\"><wp:posOffset>-100</wp:posOffset></wp:positionH>"
                 "<wp:positionV relativeFrom=\"line\"><wp:align>bottom</wp:align></wp:positionV>"
                 "<wp:wrapTight wrapText=\"largest\"/>");
    FloatLayout wanted;
    wanted.wrap = WrapMode::Tight;
    wanted.side = WrapSide::Largest;
    wanted.horizontal = {FloatOrigin::Page, -100, {}};
    wanted.vertical = {FloatOrigin::Line, 0, FloatAlignment::End};
    wanted.distanceTop = 1;
    wanted.distanceBottom = 2;
    wanted.distanceLeft = 3;
    wanted.distanceRight = 4;
    wanted.stackOrder = 4294967295U;
    wanted.allowOverlap = wanted.layoutInCell = false;
    wanted.lockAnchor = true;
    CHECK(image.layout == wanted);
    CHECK(floating("behindDoc=\"1\"", "<wp:wrapNone/>").layout.value_or(FloatLayout{}).wrap ==
          WrapMode::Behind);
    CHECK(floating("", "<wp:wrapNone/>").layout.value_or(FloatLayout{}).wrap == WrapMode::InFront);
    CHECK(floating("", "<wp:wrapTopAndBottom/>").layout.value_or(FloatLayout{}).wrap ==
          WrapMode::TopAndBottom);
    const Image simple = floating("simplePos=\"1\"", "<wp:simplePos x=\"7\" y=\"8\"/>");
    CHECK(simple.layout.value_or(FloatLayout{}).horizontal == FloatPosition{FloatOrigin::Page, 7, {}});
    CHECK(simple.layout.value_or(FloatLayout{}).vertical == FloatPosition{FloatOrigin::Page, 8, {}});
}

TEST_CASE("docx: a place of a picture that the model does not have is reported, and stays in its XML") {
    const ImportResult result =
        readDrawing("<w:drawing><wp:anchor><wp:positionH "
                    "relativeFrom=\"insideMargin\"><wp:align>left</wp:align></wp:positionH>"
                    "<wp:extent cx=\"0\" cy=\"99999999999999999\"/>" +
                    graphic("r:embed=\"i1\"") + "</wp:anchor></w:drawing>");
    CHECK(imageOf(result).layout.value_or(FloatLayout{}).horizontal ==
          FloatPosition{FloatOrigin::Margin, 0, FloatAlignment::Start});
    CHECK(imageOf(result).width == 1);
    CHECK(imageOf(result).height > 0);
    CHECK(linesOf(result.report) ==
          Lines{"Approximated OutOfRange wp:extent cx", "Approximated OutOfRange wp:extent cy",
                "Approximated UnsupportedValue wp:positionH relativeFrom=insideMargin"});
}

TEST_CASE("docx: a picture beside the text is told of only if it is shown in a simpler way") {
    const auto linesFor = [](const std::string& places, const std::string& wrap) {
        return linesOf(readDrawing("<w:drawing><wp:anchor>" + places + "<wp:extent cx=\"9\" cy=\"9\"/>" +
                                   wrap + graphic("r:embed=\"i1\"") + "</wp:anchor></w:drawing>")
                           .report);
    };
    const auto across = [](const std::string& from, const std::string& align) {
        return "<wp:positionH relativeFrom=\"" + from + "\"><wp:align>" + align +
               "</wp:align></wp:positionH>";
    };
    const Lines none, simpler{"Preserved NotShown wp:anchor"};
    CHECK(linesFor(across("margin", "right"), "<wp:wrapSquare wrapText=\"bothSides\"/>") == none);
    CHECK(linesFor(across("page", "center"), "<wp:wrapTopAndBottom/>") == none);
    CHECK(linesFor(across("column", "left"), "<wp:wrapNone/>") == none);
    CHECK(linesFor(across("margin", "outside"), "<wp:wrapNone/>") == simpler);
    CHECK(linesFor(across("character", "left"), "<wp:wrapNone/>") == simpler);
    CHECK(linesFor(across("margin", "left"), "<wp:wrapTight wrapText=\"bothSides\"/>") == simpler);
    CHECK(linesFor(across("margin", "left"), "<wp:wrapThrough wrapText=\"bothSides\"/>") == simpler);
    // One that keeps others away, and in a cell one that counts from the page.
    const auto linesWith = [](const std::string& attribute, bool isInCell) {
        const std::string paragraph = "<w:p><w:r><w:t>a</w:t><w:drawing><wp:anchor " + attribute +
                                      "><wp:extent cx=\"9\" cy=\"9\"/><wp:wrapNone/>" +
                                      graphic("r:embed=\"i1\"") + "</wp:anchor></w:drawing></w:r></w:p>";
        return linesOf(
            read(docx(isInCell ? "<w:tbl><w:tblGrid><w:gridCol w:w=\"900\"/></w:tblGrid><w:tr><w:tc>" +
                                     paragraph + "</w:tc></w:tr></w:tbl><w:p/>"
                               : paragraph,
                      {media("i1", "PNG")}))
                .report);
    };
    for (const bool isInCell : {false, true}) {
        CHECK(linesWith("allowOverlap=\"1\" layoutInCell=\"1\"", isInCell) == none);
        CHECK(linesWith("allowOverlap=\"0\"", isInCell) == simpler);
        CHECK(linesWith("layoutInCell=\"0\"", isInCell) == (isInCell ? simpler : none));
    }
}

TEST_CASE("docx: a linked picture is never fetched and stays a link") {
    const ImportResult result = readDrawing(
        inlineDrawing("r:link=\"rId5\""), {},
        {relationshipTo("rId5", "image", "http://example.org/a.png") + " TargetMode=\"External\""});
    CHECK(imageOf(result).blob.bytes().empty());
    CHECK(imageOf(result).original->relationships.at(0).external);
    CHECK(linesOf(result.report) == Lines{"Preserved LinkedPicture http://example.org/a.png"});
}

TEST_CASE("docx: a picture without its part keeps its place") {
    const ImportResult result = readDrawing(inlineDrawing("r:embed=\"gone\""));
    CHECK(imageOf(result).blob.bytes().empty());
    CHECK(linesOf(result.report) == Lines{"Lost MissingTarget a:blip gone"});
}

TEST_CASE("docx: drawings that are no picture are kept as they are") {
    const std::string chart =
        "<w:drawing><wp:inline><wp:extent cx=\"1\" cy=\"1\"/><a:graphic><a:graphicData "
        "uri=\"x\"><x:chart r:id=\"i1\"/></a:graphicData></a:graphic></wp:inline></w:drawing>";
    for (const std::string& drawing :
         {chart, std::string("<w:drawing/>"), std::string("<w:drawing><wp:inline/><wp:inline/></w:drawing>"),
          std::string("<w:drawing><wp:anchor><a:graphic/></wp:anchor></w:drawing>")}) {
        const ImportResult result = readDrawing(drawing);
        CHECK(std::get<Ref<OpaqueInline>>(paragraphAt(result, 0).objects.at(0))->xml->xml == drawing);
        CHECK(linesOf(result.report) == Lines{"Preserved UnknownElement w:drawing"});
    }
    CHECK(std::get<Ref<OpaqueInline>>(paragraphAt(readDrawing(chart), 0).objects.at(0))->xml->label ==
          u"Chart");
}

TEST_CASE("docx: a place of a picture that has an alternative for older programs is read from that") {
    const Image image = floating(
        "",
        "<mc:AlternateContent><mc:Choice Requires=\"wp14\"><wp:positionH relativeFrom=\"page\"><x:percent/>"
        "</wp:positionH></mc:Choice><mc:Fallback><wp:positionH relativeFrom=\"page\"><wp:posOffset>5"
        "</wp:posOffset></wp:positionH></mc:Fallback></mc:AlternateContent>");
    CHECK(image.layout.value_or(FloatLayout{}).horizontal == FloatPosition{FloatOrigin::Page, 5, {}});
}

TEST_CASE("docx: a picture that is turned or mirrored in the file is reported") {
    const auto reportWith = [](std::string_view shape) {
        std::string drawing = inlineDrawing("r:embed=\"i1\"");
        drawing.insert(drawing.find("</pic:pic>"),
                       "<pic:spPr><a:xfrm " + std::string(shape) + "/></pic:spPr>");
        return linesOf(readDrawing(drawing).report);
    };
    CHECK(reportWith("rot=\"5400000\"") == Lines{"Preserved NotShown a:xfrm"});
    CHECK(reportWith("flipH=\"1\"") == Lines{"Preserved NotShown a:xfrm"});
    CHECK(reportWith("rot=\"0\" flipV=\"0\"").empty());
}
