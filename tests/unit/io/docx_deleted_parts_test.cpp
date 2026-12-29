#include "core/commands/text.h"
#include "core/edit/editor.h"
#include "io/docx/part_name.h"
#include "support/docx.h"
#include "support/docx_out.h"
#include "support/kept.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

// The data of a chart, a drawing or an embedded object goes with it, and comes back with it (SPEC 8.4).

namespace {

std::string run(std::string_view inside) { return "<w:r>" + std::string(inside) + "</w:r>"; }
std::string words(std::string_view text) { return run("<w:t>" + std::string(text) + "</w:t>"); }
std::string drawing(const std::string& inside) {
    return run("<w:drawing><wp:inline><a:graphic><a:graphicData>" + inside +
               "</a:graphicData></a:graphic></wp:inline></w:drawing>");
}
std::string chart(const std::string& id) {
    return drawing("<c:chart xmlns:c=\"urn:c\" r:id=\"" + id + "\"/>");
}
const char* const microsoft = "http://schemas.microsoft.com/office/";

// "a", a chart, "b", SmartArt, "c", an embedded object, "d", a control, "e", and `more`.
std::vector<RawEntry> withObjects(const std::string& more = "", const std::vector<DocxPart>& others = {}) {
    const std::string art =
        drawing("<d:relIds xmlns:d=\"urn:d\" r:dm=\"dm\" r:lo=\"lo\" r:qs=\"qs\" r:cs=\"cs\"/>");
    const std::string object =
        run("<w:object><v:shape xmlns:v=\"urn:schemas-microsoft-com:vml\"><v:imagedata "
            "r:id=\"preview\"/></v:shape>"
            "<o:OLEObject xmlns:o=\"urn:schemas-microsoft-com:office:office\" r:id=\"ole\"/></w:object>");
    const std::string control = run("<w:object><w:control r:id=\"control\"/></w:object>");
    const auto part = [](const std::string& id, const std::string& kind, const std::string& name,
                         const std::string& content) {
        return DocxPart{id, kind, "word/" + name, "application/xml", content};
    };
    std::vector<DocxPart> parts{part("chart", "chart", "charts/chart1.xml", "<x/>"),
                                part("dm", "diagramData", "diagrams/data1.xml",
                                     "<d:dataModel xmlns:d=\"urn:d\"><e:dataModelExt xmlns:e=\"urn:e\" "
                                     "relId=\"picture\"/></d:dataModel>"),
                                part("lo", "diagramLayout", "diagrams/layout1.xml", "<x/>"),
                                part("qs", "diagramQuickStyle", "diagrams/quickStyle1.xml", "<x/>"),
                                part("cs", "diagramColors", "diagrams/colors1.xml", "<x/>"),
                                part("picture", std::string(microsoft) + "2007/relationships/diagramDrawing",
                                     "diagrams/drawing1.xml", "<x/>"),
                                part("ole", "oleObject", "embeddings/oleObject1.bin", "ole"),
                                part("control", "control", "activeX/activeX1.xml", "<x/>"),
                                part("custom", "customXml", "../customXml/item1.xml", "<x/>"),
                                part("mystery", "urn:mystery", "mystery.xml", "<x/>")};
    parts.at(8).name = "customXml/item1.xml";
    parts.insert(parts.end(), others.begin(), others.end());
    std::vector<RawEntry> entries = entriesOf(
        rootOf("document", "<w:body><w:p>" + words("a") + chart("chart") + words("b") + art + words("c") +
                               object + words("d") + control + words("e") + "</w:p>" + more + "</w:body>"),
        parts, {relationshipTo("preview", "image", "media/preview.png")});
    const auto add = [&](const std::string& name, const std::string& content) {
        entries.push_back({"word/" + name, content});
    };
    add("charts/_rels/chart1.xml.rels",
        relationshipsPart({relationshipTo("rId1", "package", "../embeddings/sheet1.xlsx"),
                           relationshipTo("rId2", std::string(microsoft) + "2011/relationships/chartStyle",
                                          "style1.xml")}));
    add("charts/style1.xml", "<x/>");
    add("embeddings/sheet1.xlsx", "sheet");
    add("activeX/_rels/activeX1.xml.rels",
        relationshipsPart({relationshipTo(
            "rId1", std::string(microsoft) + "2006/relationships/activeXControlBinary", "activeX1.bin")}));
    add("activeX/activeX1.bin", "active");
    add("media/preview.png", pngFile());
    return entries;
}

Document opened(const std::vector<RawEntry>& entries) { return read(zipOf(entries)).document; }

// Deletes from the first paragraph.
void remove(Editor& editor, std::uint32_t from, std::uint32_t to) {
    const BlockId line = get<Paragraph>(body(editor.document()), 0).id;
    REQUIRE(editor.run(insertText(editor.context(), u"", TextRange{{line, from}, {line, to}})).ok());
}

Lines chartParts() {
    return {"word/charts/chart1.xml", "word/charts/style1.xml", "word/embeddings/sheet1.xlsx"};
}
Lines artParts() {
    return {"word/diagrams/data1.xml", "word/diagrams/layout1.xml", "word/diagrams/quickStyle1.xml",
            "word/diagrams/colors1.xml", "word/diagrams/drawing1.xml"};
}
Lines objectParts() { return {"word/embeddings/oleObject1.bin", "word/media/preview.png"}; }
Lines controlParts() { return {"word/activeX/activeX1.xml", "word/activeX/activeX1.bin"}; }
Lines otherParts() { return {"customXml/item1.xml", "word/mystery.xml"}; }

void checkParts(const Document& document, const Lines& there, const Lines& gone) {
    const Written written = write(document);
    CHECK(verified(document, written.file) == "");
    const OpcPackage package = packageOf(written.file);
    for (const std::string& each : there) {
        CAPTURE(each);
        CHECK(package.find(each) != nullptr);
    }
    for (const std::string& each : gone) {
        CAPTURE(each);
        CHECK(package.find(each) == nullptr);
    }
    // Nothing leads to a part that is not there.
    for (const auto& [key, part] : package.parts())
        for (const Relationship& each : package.relationships(part.entry.name)) {
            CAPTURE(part.entry.name, each.target);
            const auto name = resolveTarget(part.entry.name, each.target);
            CHECK((each.external || (name && package.find(*name) != nullptr)));
        }
}

Lines both(Lines first, const Lines& second) {
    first.insert(first.end(), second.begin(), second.end());
    return first;
}

} // namespace

TEST_CASE("docx writer: the data of a deleted object goes, and comes back when that is undone") {
    const Lines all =
        both(both(both(both(chartParts(), artParts()), objectParts()), controlParts()), otherParts());
    Editor editor(opened(withObjects()));
    checkParts(editor.document(), all, {});
    const std::vector<std::pair<std::uint32_t, Lines>> objects{
        {1, chartParts()}, {3, artParts()}, {5, objectParts()}, {7, controlParts()}};
    for (const auto& [at, parts] : objects) {
        CAPTURE(at);
        remove(editor, at, at + 1);
        Lines rest = otherParts();
        for (const auto& [other, theirs] : objects)
            if (other != at)
                rest = both(rest, theirs);
        checkParts(editor.document(), rest, parts);
        REQUIRE(editor.undo());
        checkParts(editor.document(), all, {});
        CHECK(partOf(write(editor.document()).file, "word/_rels/document.xml.rels") ==
              partOf(write(opened(withObjects())).file, "word/_rels/document.xml.rels"));
    }
    remove(editor, 0, 9);
    checkParts(editor.document(), otherParts(),
               both(both(both(chartParts(), artParts()), objectParts()), controlParts()));
}

TEST_CASE("docx writer: the data of an object stays while its deletion is only tracked") {
    Editor editor(opened(withObjects()));
    editor.setAuthor(u"Ann");
    editor.setTracking(true);
    remove(editor, 0, 9);
    checkParts(editor.document(), both(both(both(chartParts(), artParts()), objectParts()), controlParts()),
               {});
}

TEST_CASE("docx writer: the data of an object stays while anything else needs it") {
    SECTION("the same chart in the text") {
        Editor editor(opened(withObjects("<w:p>" + chart("chart") + "</w:p>")));
        remove(editor, 1, 2);
        checkParts(editor.document(), chartParts(), {});
    }
    SECTION("the same chart in a header") {
        std::vector<RawEntry> entries =
            withObjects("<w:sectPr><w:headerReference w:type=\"default\" r:id=\"header1\"/></w:sectPr>",
                        {headerPart("header1", "<w:p>" + chart("own") + "</w:p>")});
        entries.push_back({"word/_rels/header1.xml.rels",
                           relationshipsPart({relationshipTo("own", "chart", "charts/chart1.xml")})});
        Editor editor(opened(entries));
        remove(editor, 0, 9);
        checkParts(editor.document(), chartParts(), artParts());
    }
}

TEST_CASE("docx writer: the data of an object in a note goes with the note") {
    std::vector<RawEntry> entries =
        withObjects("", {notes("<w:footnote w:id=\"2\"><w:p>" + chart("own") + "</w:p></w:footnote>")});
    entries.push_back({"word/_rels/notes.xml.rels",
                       relationshipsPart({relationshipTo("own", "chart", "charts/chart9.xml")})});
    entries.push_back({"word/charts/chart9.xml", "<x/>"});
    std::string& main = entryNamed(entries, "word/document.xml").packed;
    main.replace(main.find(words("e")), words("e").size(), run("<w:footnoteReference w:id=\"2\"/>"));
    Editor editor(opened(entries));
    checkParts(editor.document(), {"word/charts/chart9.xml"}, {});
    remove(editor, 8, 9);
    checkParts(editor.document(), chartParts(), {"word/charts/chart9.xml"});
}

TEST_CASE("docx writer: a part that an unknown one refers to stays") {
    std::vector<RawEntry> entries = withObjects();
    entries.push_back({"word/_rels/mystery.xml.rels",
                       relationshipsPart({relationshipTo("rId1", "package", "embeddings/sheet1.xlsx")})});
    Editor editor(opened(entries));
    remove(editor, 1, 2);
    checkParts(editor.document(), {"word/embeddings/sheet1.xlsx"}, {"word/charts/chart1.xml"});
}

TEST_CASE("docx writer: a picture stays that older drawings name in their own way") {
    const std::string start = "<w:pict><v:shape xmlns:v=\"urn:schemas-microsoft-com:vml\"><v:imagedata ";
    const std::string end = "/></v:shape></w:pict>";
    const auto withShape = [&](const std::string& name) {
        std::vector<RawEntry> entries =
            entriesOf(rootOf("document", "<w:body><w:p>" + run(start + name + end) + "</w:p></w:body>"), {},
                      {relationshipTo("im", "image", "media/im.png")});
        entries.push_back({"word/media/im.png", pngFile()});
        return entries;
    };
    SECTION("with o:relid") {
        Editor editor(
            opened(withShape("xmlns:o=\"urn:schemas-microsoft-com:office:office\" o:relid=\"im\"")));
        checkParts(editor.document(), {"word/media/im.png"}, {});
        const std::string file = write(editor.document()).file;
        OpcPackage package = packageOf(file); // the check knows it too
        REQUIRE(package.setRelationships("word/document.xml", {}).ok());
        MemorySink sink;
        REQUIRE(package.write(sink).ok());
        std::string broken;
        for (const std::byte each : sink.bytes())
            broken += static_cast<char>(each);
        CHECK(verified(editor.document(), broken).find("im leads nowhere") != std::string::npos);
        remove(editor, 0, 1);
        checkParts(editor.document(), {}, {"word/media/im.png"});
    }
    SECTION("with a name that nobody knows") {
        checkParts(opened(withShape("x:picture=\"im\"")), {"word/media/im.png"}, {});
    }
}
