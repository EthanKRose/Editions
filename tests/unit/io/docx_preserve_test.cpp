#include "core/commands/text.h"
#include "core/edit/editor.h"
#include "support/docx.h"
#include "support/docx_law.h"
#include "support/docx_out.h"
#include "support/full_docx.h"
#include "support/kept.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

using namespace de;
using namespace de::test;
using docx_law::canonical;

namespace {

// The first place of the text in the body.
Position placeOf(const Document& document, std::u16string_view text) {
    Position result;
    eachNode(body(document), [&]([[maybe_unused]] const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
            if (const std::size_t at = node->text.find(text);
                at != node->text.npos && result.block == BlockId{})
                result = {node->id, static_cast<std::uint32_t>(at)};
    });
    REQUIRE(result.block != BlockId{});
    return result;
}

void replace(Editor& editor, std::u16string_view old, std::u16string_view text) {
    const Position from = placeOf(editor.document(), old);
    const Position to{from.block, from.offset + static_cast<std::uint32_t>(old.size())};
    REQUIRE(editor.run(insertText(editor.context(), text, TextRange{from, to})).ok());
}

// The parts of `now` that have other bytes than in `before`, or are in one of them only.
std::set<std::string> changedParts(const OpcPackage& before, const OpcPackage& now) {
    std::set<std::string> result;
    for (const auto* const each : {&before, &now})
        for (const auto& [key, part] : each->parts())
            if (before.find(key) == nullptr || now.find(key) == nullptr ||
                partOf(before, key) != partOf(now, key))
                result.insert(key);
    return result;
}

void change(std::string& text, std::string_view old, std::string_view now) {
    const std::size_t at = text.find(old);
    REQUIRE(at != std::string::npos);
    text.replace(at, old.size(), now);
}

} // namespace

TEST_CASE("docx writer: a file with one word changed keeps all of the rest") {
    const std::string file = zipOf(fullDocx());
    const Document opened = read(file).document;
    Editor editor(opened);
    editor.setTracking(false);
    replace(editor, u"Plain", u"Changed");
    ExportContext context;
    context.author = u"Dee";
    context.time = "2026-12-21T10:00:00Z";
    const Written written = write(editor.document(), context);
    CHECK(linesOf(written.report) == Lines{});
    CHECK(verified(editor.document(), written.file) == "");

    // Only these are written from the model, and what they say is still the same.
    const OpcPackage before = packageOf(file);
    const OpcPackage now = packageOf(written.file);
    CHECK(changedParts(before, now) ==
          std::set<std::string>{"docprops/core.xml", "word/_rels/document.xml.rels",
                                "word/_rels/header1.xml.rels", "word/comments.xml",
                                "word/commentsextended.xml", "word/commentsids.xml", "word/document.xml",
                                "word/footer1.xml", "word/header1.xml", "word/notes.xml",
                                "word/numbering.xml", "word/styles.xml"});
    const Document again = read(written.file).document;
    CHECK(KeptText::of(again) == KeptText::of(opened));
    CHECK(differenceOf(canonical(again, true), canonical(editor.document(), true)) == "");
    const auto endOf = [](const OpcPackage& package, std::string_view name) {
        const auto all = package.relationships(name);
        return std::vector<Relationship>(all.begin(), all.end());
    };
    for (const std::string_view name : {"", "word/document.xml", "word/header1.xml"})
        CHECK(endOf(now, name) == endOf(before, name));

    const std::string core = partOf(now, "docProps/core.xml");
    CHECK(core.find("<dc:creator>Ann</dc:creator>") != std::string::npos);
    CHECK(core.find("<cp:lastModifiedBy>Dee</cp:lastModifiedBy>") != std::string::npos);
    CHECK(core.find(">2026-12-21T10:00:00Z</dcterms:modified>") != std::string::npos);
    CHECK(core.find("Bo") == std::string::npos);
    CHECK(partOf(now, "word/document.xml").find("Ignorable=\"w14 ") != std::string::npos);
}

TEST_CASE("docx writer: tracked changes of several authors stay when text beside them is edited") {
    const Document opened = read(zipOf(fullDocx())).document;
    Editor editor(opened);
    editor.setTracking(false);
    replace(editor, u"stays", u"remains");
    replace(editor, u"added", u"put in");
    const Document again = read(write(editor.document()).file).document;
    CHECK(differenceOf(canonical(again, true), canonical(editor.document(), true)) == "");
    const auto changes = [](const Document& document) {
        const std::string xml = partOf(write(document).file, "word/document.xml");
        Lines result;
        for (const std::string_view name :
             {"<w:ins ", "<w:del ", "<w:moveFrom ", "<w:moveTo ", "<w:rPrChange ", "<w:pPrChange "})
            for (const std::string_view author : {"Ann", "Bo", "Cy"}) {
                std::size_t count = 0;
                for (std::size_t at = xml.find(name); at != std::string::npos; at = xml.find(name, at + 1))
                    count +=
                        xml.substr(at, xml.find('>', at) - at)
                                    .find("w:author=\"" + std::string(author) + "\"") != std::string::npos
                            ? 1
                            : 0;
                if (count != 0)
                    result.push_back(std::string(name.substr(3)) + std::string(author) + " " +
                                     std::to_string(count));
            }
        return result;
    };
    CHECK(changes(editor.document()) ==
          Lines{"ins Ann 3", "del Bo 2", "moveFrom Bo 1", "moveTo Bo 1", "rPrChange Cy 1", "pPrChange Cy 1"});
    CHECK(changes(again) == changes(opened));
}

TEST_CASE("docx writer: notes and comments that only kept content mentions stay in the file") {
    const std::string box =
        "<w:p><w:r><w:pict><w:txbxContent><w:p><w:r><w:footnoteReference w:id=\"7\"/><w:commentReference "
        "w:id=\"0\"/><w:commentReference "
        "w:id=\"1\"/></w:r></w:p></w:txbxContent></w:pict></w:r><w:r><w:t>text</w:t></w:r></w:p>";
    const std::string note =
        "<w:footnote w:id=\"7\"><w:p><w:r><w:t>in the box</w:t></w:r></w:p></w:footnote>";
    const ImportResult opened =
        read(docx(box, {notes(note + "<w:footnote w:id=\"8\"><w:p/></w:footnote>"),
                        comments("<w:comment w:id=\"0\" w:author=\"A\"><w:p/></w:comment>")}));
    CHECK(linesOf(opened.report) == Lines{"Preserved UnknownElement w:pict",
                                          "Lost UnknownElement w:footnote 8",
                                          "Preserved NotShown w:comment"});
    // New ones do not get their IDs.
    Document document = opened.document;
    Paragraph line = p({obj(NoteRef{{90}, false})});
    line.id = {900};
    std::vector<Block> all(body(document).begin(), body(document).end());
    all.emplace_back(ref(line));
    document = withBody(document, BlockList(all));
    Paragraph text = p(u"new");
    text.id = {901};
    document = withStory(document, {{90}, StoryKind::Footnote, blocks(text), {}});
    text.id = {902};
    document = withStory(document, {{91}, StoryKind::Comment, blocks(text), {}});
    std::vector<Comment> table(document.comments->all().begin(), document.comments->all().end());
    table.push_back({});
    table.back().id = {50};
    table.back().story = {91};
    document.comments = ref(CommentTable(table));
    AnchorPayload place;
    place.comment = {50};
    document.anchors = ref(AnchorTable(
        std::vector<AnchorRecord>{{{{1}, AnchorKind::CommentRange, {{900}, 0}, {{900}, 1}}, ref(place)}}));
    REQUIRE(validate(document).empty());

    const Written written = write(document);
    CHECK(verified(document, written.file) == "");
    const std::string noteXml = partOf(written.file, "word/notes.xml");
    CHECK(noteXml.find("in the box") != std::string::npos);
    CHECK(noteXml.find("<w:footnote w:id=\"1\">") != std::string::npos);
    CHECK(partOf(written.file, "word/comments.xml").find("w:id=\"2\"") != std::string::npos);
    CHECK(partOf(written.file, "word/comments.xml").find("w:id=\"1\"") == std::string::npos);
    CHECK(partOf(written.file, "word/document.xml").find("<w:footnoteReference w:id=\"1\"/>") !=
          std::string::npos);
}

TEST_CASE("docx writer: a control loses the link to its data when its text is another one") {
    const std::string bound = "<w:sdt><w:sdtPr><w:alias w:val=\"Name\"/><w:showingPlcHdr/><w:dataBinding "
                              "w:xpath=\"/x\" w:storeItemID=\"{1}\"/></w:sdtPr><w:sdtContent><w:r><w:t "
                              "xml:space=\"preserve\">old name</w:t></w:r></w:sdtContent></w:sdt>";
    const Document opened = read(docx("<w:p>" + bound + "<w:r><w:t>beside</w:t></w:r></w:p>")).document;
    Editor editor(opened);
    replace(editor, u"beside", u"other");
    const Written same = write(editor.document());
    CHECK(linesOf(same.report) == Lines{});
    CHECK(partOf(same.file, "word/document.xml").find("<w:showingPlcHdr/><w:dataBinding ") !=
          std::string::npos);
    replace(editor, u"old", u"new");
    const Written other = write(editor.document());
    CHECK(linesOf(other.report) == Lines{"Lost UnknownElement w:dataBinding"});
    CHECK(partOf(other.file, "word/document.xml").find("<w:sdtPr><w:alias w:val=\"Name\"/></w:sdtPr>") !=
          std::string::npos);
    CHECK(verified(editor.document(), other.file) == "");
}

TEST_CASE("docx writer: a control loses the value it stores when its text is another one") {
    const auto [props, stored, left] = GENERATE(
        std::tuple{"<w:date w:fullDate=\"2024-05-01T00:00:00Z\"><w:lid w:val=\"en-US\"/></w:date>",
                   "w:fullDate", "<w:date><w:lid w:val=\"en-US\"/></w:date>"},
        std::tuple{"<w:comboBox w:lastValue=\"1\"><w:listItem w:value=\"1\"/></w:comboBox>", "w:lastValue",
                   "<w:comboBox><w:listItem w:value=\"1\"/></w:comboBox>"},
        std::tuple{"<w:dropDownList w:lastValue=\"1\"/>", "w:lastValue", "<w:dropDownList/>"},
        std::tuple{
            "<w14:checkbox><w14:checked w14:val=\"1\"/><w14:checkedState w14:val=\"2612\"/></w14:checkbox>",
            "w14:checked ", "<w14:checkbox><w14:checkedState w14:val=\"2612\"/></w14:checkbox>"});
    CAPTURE(props);
    Editor editor(
        read(docx("<w:p><w:sdt xmlns:w14=\"http://schemas.microsoft.com/office/word/2010/wordml\">"
                  "<w:sdtPr>" +
                  std::string(props) +
                  "</w:sdtPr><w:sdtContent><w:r><w:t>old</w:t></w:r></w:sdtContent></w:sdt><w:r><w:t>"
                  "beside</w:t></w:r></w:p>"))
            .document);
    replace(editor, u"beside", u"other");
    CHECK(partOf(write(editor.document()).file, "word/document.xml").find(props) != std::string::npos);
    replace(editor, u"old", u"new");
    const Written other = write(editor.document());
    // Only a box says something else then: without the value it is not ticked.
    CHECK(linesOf(other.report) ==
          (stored == std::string_view("w14:checked ") ? Lines{"Lost UnknownElement w14:checked"} : Lines{}));
    const std::string xml = partOf(other.file, "word/document.xml");
    CAPTURE(xml);
    CHECK(xml.find(stored) == std::string::npos);
    CHECK(xml.find(left) != std::string::npos);
    CHECK(verified(editor.document(), other.file) == "");
}

TEST_CASE("docx writer: signatures go, a template becomes a document, and damaged parts stay") {
    std::vector<RawEntry> entries = fullDocx();
    entries.push_back({"_xmlsignatures/sig1.xml", "<Signature/>"});
    std::string& types = entryNamed(entries, "[Content_Types].xml").packed;
    change(types, "document.main+xml", "template.main+xml");
    change(types, "<Override",
           "<Override PartName=\"/_xmlsignatures/sig1.xml\" "
           "ContentType=\"application/vnd.openxmlformats-package.digital-signature-xmlsignature+xml\"/>"
           "<Override");
    change(entryNamed(entries, "_rels/.rels").packed, "</Rel",
           "<Relationship Id=\"rId9\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/"
           "digital-signature/origin\" Target=\"_xmlsignatures/sig1.xml\"/></Rel");
    entryNamed(entries, "word/numbering.xml").packed = "<broken";
    entryNamed(entries, "word/mystery/data.bin").crc = 5;
    const Document opened = read(zipOf(entries)).document;
    const Written written = write(opened);
    CHECK(linesOf(written.report) == Lines{"Lost UnknownElement digital-signature"});
    const OpcPackage now = packageOf(written.file);
    CHECK(now.find("_xmlsignatures/sig1.xml") == nullptr);
    CHECK(now.relationships("").size() == 2);
    CHECK(now.mainPart()->contentType == mainType);
    CHECK(partOf(now, "word/numbering.xml") == "<broken");
    CHECK(now.find("word/mystery/data.bin")->isDamaged);
    CHECK(verified(opened, written.file) == "");
}

TEST_CASE(
    "docx writer: headers, links, pictures and charts that are gone from the document go from the file") {
    Document document = read(zipOf(fullDocx())).document;
    document.finalSection = emptyOf<SectionProps>();
    document = withBody(document, blocks(p(u"all new")));
    document.anchors = emptyOf<AnchorTable>();
    const OpcPackage now = packageOf(write(document).file);
    for (const std::string_view gone :
         {"word/header1.xml", "word/footer1.xml", "word/media/image1.png", "word/charts/chart1.xml"})
        CHECK(now.find(gone) == nullptr);
    for (const std::string_view kept : {"word/mystery/data.bin", "customXml/item1.xml"})
        CHECK(now.find(kept) != nullptr);
    for (const Relationship& each : now.relationships("word/document.xml"))
        CHECK_FALSE((each.type.ends_with("/hyperlink") || each.type.ends_with("/image") ||
                     each.type.ends_with("/header")));
}

TEST_CASE("docx writer: a control of Word 2013 loses the link to its data, too") {
    // A section that repeats, each time with the value from the data.
    const std::string bound = "<w15:dataBinding w:xpath=\"/x\" w:storeItemID=\"{1}\"/>";
    const std::string sdt =
        "<w:sdt xmlns:w15=\"http://schemas.microsoft.com/office/word/2012/wordml\"><w:sdtPr>" + bound +
        "<w15:repeatingSection/></w:sdtPr><w:sdtContent><w:sdt><w:sdtPr><w15:repeatingSectionItem/></w:sdtPr>"
        "<w:sdtContent><w:p><w:r><w:t>old "
        "name</w:t></w:r></w:p></w:sdtContent></w:sdt></w:sdtContent></w:sdt>";
    Editor editor(read(docx(sdt + "<w:p><w:r><w:t>beside</w:t></w:r></w:p>")).document);
    replace(editor, u"beside", u"other");
    const Written same = write(editor.document());
    CHECK(linesOf(same.report) == Lines{});
    CHECK(partOf(same.file, "word/document.xml").find(bound) != std::string::npos);
    replace(editor, u"old", u"new");
    const Written other = write(editor.document());
    CHECK(linesOf(other.report) == Lines{"Lost UnknownElement w15:dataBinding"});
    CHECK(partOf(other.file, "word/document.xml").find("dataBinding") == std::string::npos);
    CHECK(partOf(other.file, "word/document.xml").find("<w15:repeatingSection/>") != std::string::npos);
    CHECK(verified(editor.document(), other.file) == "");
}

TEST_CASE("docx writer: nobody is named as the last one who changed a file if that is not known") {
    const Document opened = read(zipOf(fullDocx())).document;
    REQUIRE(partOf(write(opened).file, "docProps/core.xml").find("lastModifiedBy") != std::string::npos);
    ExportContext context;
    context.time = "2026-12-21T10:00:00Z";
    const std::string core = partOf(write(opened, context).file, "docProps/core.xml");
    CHECK(core.find("lastModifiedBy") == std::string::npos);
    CHECK(core.find("<dc:creator>Ann</dc:creator>") != std::string::npos);
    CHECK(core.find(">2026-12-21T10:00:00Z</dcterms:modified>") != std::string::npos);
}
