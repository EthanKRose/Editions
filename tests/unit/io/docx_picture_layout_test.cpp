#include "core/commands/images.h"
#include "core/edit/editor.h"
#include "support/docx.h"
#include "support/docx_out.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// What stays of the XML of a picture whose place on the page was changed.
namespace de::test::picture_layout {

namespace {

constexpr std::string_view about =
    " name=\"Logo\" descr=\"d\" title=\"T\"><a:hlinkClick r:id=\"go\" tooltip=\"tip\"/>"
    "<a:extLst><a:ext uri=\"u\"/></a:extLst></wp:docPr>";
constexpr std::string_view locks = "<wp:cNvGraphicFramePr><a:graphicFrameLocks noChangeAspect=\"1\"/>"
                                   "</wp:cNvGraphicFramePr>";
constexpr std::string_view effect = "<wp:effectExtent l=\"1\" t=\"2\" r=\"3\" b=\"4\"/>";
constexpr std::string_view extent = "<wp:extent cx=\"914400\" cy=\"457200\"/>";
constexpr std::string_view across =
    "<wp:positionH relativeFrom=\"page\"><wp:posOffset>5</wp:posOffset></wp:positionH>";
constexpr std::string_view down =
    "<wp:positionV relativeFrom=\"line\"><wp:align>bottom</wp:align></wp:positionV>";
constexpr std::string_view contour =
    "<wp:wrapTight wrapText=\"left\"><wp:wrapPolygon edited=\"1\"><wp:start x=\"9\" "
    "y=\"0\"/><wp:lineTo x=\"0\" y=\"7\"/><wp:lineTo x=\"9\" y=\"0\"/>"
    "</wp:wrapPolygon></wp:wrapTight>";
constexpr std::string_view graphic =
    "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
    "<pic:pic><pic:blipFill><a:blip r:embed=\"i1\"/></pic:blipFill></pic:pic></a:graphicData>"
    "</a:graphic>";
constexpr std::string_view share = "<x:sizeRelH relativeFrom=\"page\"/>";

std::string joined(std::initializer_list<std::string_view> parts) {
    std::string result;
    for (const std::string_view part : parts)
        result += part;
    return result;
}

std::string rest(std::string_view id) { return joined({"<wp:docPr id=\"", id, "\"", about, locks, graphic}); }
std::string inLine() {
    return joined(
        {"<w:r><w:drawing><wp:inline>", extent, effect, rest("1"), "</wp:inline></w:drawing></w:r>"});
}
std::string onPage(int order, const std::string& id = "1", std::string_view wrap = contour) {
    return joined({"<w:r><w:drawing><wp:anchor simplePos=\"0\" relativeHeight=\"", std::to_string(order),
                   "\" behindDoc=\"0\" locked=\"0\" x:own=\"1\"><wp:simplePos x=\"0\" y=\"0\"/>", across,
                   down, extent, effect, wrap, rest(id), share, "</wp:anchor></w:drawing></w:r>"});
}

// Paragraphs with one picture each, of which the first one is selected.
struct Session {
    explicit Session(const std::vector<std::string>& pictures) : editor(opened(pictures)) {
        const BlockId first = get<Paragraph>(body(editor.document()), 0).id;
        REQUIRE(editor.setSelection({{first, 0}, {first, 1}}).ok());
    }
    static Document opened(const std::vector<std::string>& pictures) {
        std::string all;
        for (const std::string& each : pictures)
            all += "<w:p>" + each + "</w:p>";
        return read(docx(all, {media("i1", pngFile())},
                         {relationshipTo("go", "hyperlink", "http://example.org/") +
                          " TargetMode=\"External\""}))
            .document;
    }
    // The main part after the command.
    std::string run(const Result<Transaction>& transaction) {
        REQUIRE(transaction.ok());
        REQUIRE_FALSE(transaction.value().steps.empty());
        REQUIRE(editor.run(transaction.value()).ok());
        const Written written = write(editor.document());
        CHECK(linesOf(written.report) == Lines{});
        CHECK(verified(editor.document(), written.file) == "");
        // Opened again, it is the same picture in the same place.
        const Document again = read(written.file).document;
        for (std::size_t i = 0; i < body(again).size(); ++i) {
            const auto imageOf = [i](const Document& document) {
                return *std::get<Ref<Image>>(get<Paragraph>(body(document), i).objects.at(0));
            };
            ImageLayout wanted = imageOf(editor.document()).layout;
            if (wanted && wanted->wrap == WrapMode::Behind)
                wanted->side = WrapSide::Both; // wp:wrapNone has none
            CHECK(imageOf(again).layout == wanted);
            CHECK(imageOf(again).altText == imageOf(editor.document()).altText);
        }
        CHECK(partOf(written.file, "word/_rels/document.xml.rels").find("http://example.org/") !=
              std::string::npos);
        return partOf(written.file, "word/document.xml");
    }
    EditContext context() { return editor.context(); }

    Editor editor;
};

int countOf(const std::string& xml, std::string_view piece) {
    int count = 0;
    for (std::size_t at = xml.find(piece); at != std::string::npos; at = xml.find(piece, at + 1))
        ++count;
    return count;
}

} // namespace

TEST_CASE("docx writer: a picture that comes out of the line keeps its link, title and name") {
    Session session({inLine()});
    const std::string xml = session.run(wrapImage(session.context(), WrapMode::Square));
    CHECK(countOf(xml, "<wp:anchor ") == 1);
    CHECK(countOf(xml, joined({"<wp:docPr id=\"1\"", about, locks})) == 1);
    CHECK(countOf(xml, joined({extent, effect, "<wp:wrapSquare "})) == 1);
}

TEST_CASE("docx writer: a picture that goes into the line keeps its link, title and name") {
    Session session({onPage(3)});
    const std::string xml = session.run(setImageLayout(session.context(), {}));
    CHECK(countOf(xml, "<wp:inline ") == 1);
    CHECK(countOf(xml, "sizeRelH") == 0); // which only a picture on the page can have
    CHECK(countOf(xml, joined({extent, effect, "<wp:docPr id=\"1\"", about, locks, "<a:graphic>"})) == 1);
}

TEST_CASE("docx writer: a picture that moves on the page keeps all but the place") {
    Session session({onPage(3)});
    FloatLayout layout = selectedImage(session.editor.document(), session.editor.selection())
                             .value_or(SelectedImage{})
                             .image->layout.value_or(FloatLayout{});
    SECTION("across") {
        layout.horizontal = {FloatOrigin::Margin, 0, FloatAlignment::Center};
        layout.distanceLeft = 8;
        const std::string xml = session.run(setImageLayout(session.context(), layout));
        CHECK(countOf(
                  xml,
                  joined({"<wp:positionH relativeFrom=\"margin\"><wp:align>center</wp:align></wp:positionH>",
                          down, extent, effect, contour, "<wp:docPr id=\"1\"", about, locks})) == 1);
        CHECK(countOf(xml, joined({share, "</wp:anchor>"})) == 1);
        CHECK(countOf(xml, "x:own=\"1\" distL=\"8\"") == 1);
    }
    SECTION("the side of the text alone") {
        layout.side = WrapSide::Right;
        const std::string xml = session.run(setImageLayout(session.context(), layout));
        std::string other(contour);
        other.replace(other.find("left"), 4, "right");
        CHECK(countOf(xml, joined({across, down, extent, effect, other})) == 1);
    }
    SECTION("behind the text") {
        const std::string xml = session.run(wrapImage(session.context(), WrapMode::Behind));
        CHECK(countOf(xml, "behindDoc=\"1\"") == 1);
        CHECK(countOf(xml, joined({across, down, extent, effect, "<wp:wrapNone/><wp:docPr id=\"1\"",
                                   about})) == 1);
        CHECK(countOf(xml, "wrapTight") == 0);
    }
}

TEST_CASE("docx writer: only the number of a picture changes when another one moves past it") {
    // Two with the same number, so that each one gets another.
    Session session({onPage(3), onPage(3, "2"), onPage(3, "3")});
    const std::string xml = session.run(orderImage(session.context(), StackMove::ToFront));
    for (const std::string& order : std::vector<std::string>{"3", "4", "5"})
        CHECK(countOf(xml, joined({"relativeHeight=\"", order,
                                   "\" behindDoc=\"0\" locked=\"0\" x:own=\"1\">"})) == 1);
    CHECK(countOf(xml, joined({"<wp:simplePos x=\"0\" y=\"0\"/>", across, down, extent, effect, contour})) ==
          3);
    for (const std::string& id : std::vector<std::string>{"1", "2", "3"})
        CHECK(countOf(xml, joined({"<wp:docPr id=\"", id, "\"", about, locks})) == 1);
    CHECK(countOf(xml, joined({share, "</wp:anchor>"})) == 3);
}

TEST_CASE("docx writer: a place that was given by simplePos or for newer programs is replaced as one") {
    const std::string newer =
        joined({"<mc:AlternateContent><mc:Choice Requires=\"x\"><wp:positionH "
                "relativeFrom=\"page\"><x:percent/></wp:positionH></mc:Choice><mc:Fallback>",
                across, "</mc:Fallback></mc:AlternateContent>"});
    const auto with = [](std::string xml, std::string_view old, std::string_view now) {
        xml.replace(xml.find(old), old.size(), now);
        return xml;
    };
    SECTION("an order leaves both as they are") {
        Session session({with(onPage(3), across, newer), onPage(4, "2")});
        CHECK(countOf(session.run(orderImage(session.context(), StackMove::ToFront)),
                      joined({newer, down})) == 1);
    }
    SECTION("a move") {
        std::string xml = with(onPage(3), across, newer);
        FloatLayout layout;
        SECTION("in place of the newer one") {}
        SECTION("in place of simplePos") {
            xml = with(xml, "simplePos=\"0\"", "simplePos=\"1\"");
            layout.vertical = {FloatOrigin::Page, 0, {}}; // as it was: only the other one changes
        }
        Session session({xml});
        const std::string now = session.run(setImageLayout(session.context(), layout));
        CHECK(countOf(now, "simplePos=\"0\"") == 1);
        CHECK(countOf(now, "<wp:positionH") == 1);
        CHECK(countOf(now, "<wp:positionV") == 1);
        CHECK(countOf(now, "AlternateContent") == 0);
    }
}

} // namespace de::test::picture_layout
