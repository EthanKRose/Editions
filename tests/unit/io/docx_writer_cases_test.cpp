#include "core/style/default_document.h"
#include "io/base/unicode.h"
#include "io/docx/word_names.h"
#include "support/docx.h"
#include "support/docx_law.h"
#include "support/docx_out.h"
#include "support/full_docx.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;
using docx_law::canonical;

namespace {

bool has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

constexpr std::string_view reference =
    "<w:p><w:r><w:t>x</w:t></w:r><w:r><w:footnoteReference w:id=\"1\"/></w:r></w:p>";
std::string noteOf(const std::string& runs) {
    return "<w:footnote w:id=\"1\"><w:p>" + runs + "</w:p></w:footnote>";
}

// The file with something put in front of the last place where this stands in a part.
std::string withInserted(const std::string& file, const std::string& name, std::string_view place,
                         std::string_view added) {
    OpcPackage package = packageOf(file);
    std::string xml = partOf(package, name);
    xml.insert(xml.rfind(place), added);
    const auto bytes = bytesOf(xml);
    const std::string type = package.find(name)->contentType;
    REQUIRE(package.setPart(name, type, {bytes.begin(), bytes.end()}).ok());
    MemorySink sink;
    REQUIRE(package.write(sink).ok());
    std::string result;
    for (const std::byte each : sink.bytes())
        result += static_cast<char>(each);
    return result;
}

} // namespace

TEST_CASE("docx writer: the number in a note keeps its look, and a new one has that of the style") {
    const std::string number =
        "<w:r><w:rPr><w:rStyle w:val=\"Mine\"/><w:color w:val=\"FF0000\"/></w:rPr><w:footnoteRef/></w:r>";
    const Document opened =
        read(docx(reference, {notes(noteOf(number + "<w:r><w:t>a</w:t></w:r>"))})).document;
    const Written written = write(opened);
    CHECK(has(partOf(written.file, "word/notes.xml"), number + "<w:r><w:t>a</w:t></w:r>"));
    CHECK(differenceOf(canonical(read(written.file).document), canonical(opened)) == "");

    // The style is known by its name: the ID is another one in each language of Word.
    Paragraph line = p({obj(NoteRef{{90}, false})});
    line.id = {1};
    Paragraph text = p(u"new");
    text.id = {2};
    Document document = withBody(defaultDocument(PageSize::Letter), blocks(line));
    document = withStory(document, {{90}, StoryKind::Footnote, blocks(text)});
    const auto numberIn = [](const Document& from) {
        const std::string xml = partOf(write(from).file, "word/footnotes.xml");
        const std::size_t end = xml.find("<w:footnoteRef/>");
        const std::size_t start = xml.rfind("<w:r>", end);
        return xml.substr(start, end - start);
    };
    CHECK(numberIn(document) == "<w:r><w:rPr><w:rStyle w:val=\"FootnoteReference\"/></w:rPr>");
    document.styles = ref(StyleSheet());
    CHECK(numberIn(document) == "<w:r><w:rPr><w:vertAlign w:val=\"superscript\"/></w:rPr>");
}

TEST_CASE("docx writer: a note without a number in its text does not get one") {
    const Document opened = read(docx(reference, {notes(noteOf("<w:r><w:t>a</w:t></w:r>"))})).document;
    const Written written = write(opened);
    CHECK_FALSE(has(partOf(written.file, "word/notes.xml"), "w:footnoteRef/"));
    CHECK(differenceOf(canonical(read(written.file).document), canonical(opened)) == "");
}

TEST_CASE("docx writer: the addresses of files are written as Word does") {
    // The one in the document, and the one in the file.
    const std::vector<std::pair<std::u16string, std::string>> cases{
        {u"\\\\server\\share\\My File.docx", "file:///\\\\server\\share\\My%20File.docx"},
        {u"C:\\x\\50% \u00E9.docx", "file:///C:\\x\\50%25%20\xC3\xA9.docx"},
        {u"d:/x", "file:///d:/x"},
        {u"file:///\\\\server\\My%20File.docx", "file:///\\\\server\\My%20File.docx"},
        {u"docs\\a b.docx", "docs\\a%20b.docx"},
        {u"https://e.org/a b?q={x}", "https://e.org/a%20b?q=%7Bx%7D"}};
    for (const auto& [url, target] : cases) {
        CAPTURE(target);
        Paragraph line = p(u"x");
        line.id = {1};
        line.runs.front().link = ref(Link{url, {}, {}});
        const Document document = withBody(defaultDocument(PageSize::Letter), blocks(line));
        const Written written = write(document);
        const OpcPackage package = packageOf(written.file);
        std::string found;
        for (const Relationship& each : package.relationships("word/document.xml"))
            if (each.external)
                found = each.target;
        CHECK(found == target);
        const Document again = read(written.file).document;
        CHECK(differenceOf(canonical(again), canonical(document)) == "");
        CHECK(write(again).file == written.file);
    }
}

TEST_CASE("docx writer: links that are more than a file may have relationships are fields") {
    const std::size_t count = Limits().relationships + 100;
    std::vector<Block> list;
    for (std::size_t i = 0; i < count; ++i) {
        Paragraph line = p(u"x");
        line.id = {i + 1};
        Link link{u"https://e.org/" + toUtf16(std::to_string(i)), {}, {}};
        if (i + 1 == count) {
            link = {u"\\\\server\\a \"b\".docx", u"place", u"a \"tip\""};
            link.unknown.attributes = {{"", "w:tgtFrame", "_blank", std::string(wordUri)},
                                       {"", "w:history", "1", std::string(wordUri)}};
        }
        line.runs.front().link = ref(std::move(link));
        list.push_back(ref(std::move(line)));
    }
    const Document document = withBody(defaultDocument(PageSize::Letter), BlockList(list));
    const Written written = write(document);
    CHECK(linesOf(written.report) == Lines{"Lost UnknownElement w:hyperlink w:history"});
    CHECK(verified(document, written.file) == "");
    const Document again = read(written.file).document;
    std::size_t same = 0;
    for (std::size_t i = 0; i + 1 < count; ++i)
        same += get<Paragraph>(body(again), i).runs.front().link->url ==
                        get<Paragraph>(body(document), i).runs.front().link->url
                    ? 1
                    : 0;
    CHECK(same == count - 1);
    const Link& last = *get<Paragraph>(body(again), count - 1).runs.front().link;
    CHECK(last.url == u"\\\\server\\a \"b\".docx");
    CHECK(last.anchor == u"place");
    CHECK(last.tooltip == u"a \"tip\"");
    CHECK(last.unknown.attributes ==
          std::vector<UnknownAttribute>{{"", "w:tgtFrame", "_blank", std::string(wordUri)}});
}

TEST_CASE("docx writer: the margins of a page have all that the format requires") {
    CHECK(has(partOf(write(defaultDocument(PageSize::Letter)).file, "word/document.xml"),
              "<w:pgMar w:top=\"1440\" w:right=\"1440\" w:bottom=\"1440\" w:left=\"1440\" w:header=\"720\" "
              "w:footer=\"720\" w:gutter=\"0\"/>"));
    const auto saved = [](const std::string& margins) {
        const Document opened = read(docx("<w:p/><w:sectPr>" + margins + "</w:sectPr>")).document;
        return partOf(write(opened).file, "word/document.xml");
    };
    // What the layout takes where a file says nothing.
    CHECK(has(saved("<w:pgMar w:left=\"200\"/>"),
              "<w:pgMar w:top=\"1440\" w:right=\"1440\" w:bottom=\"1440\" w:left=\"200\" w:header=\"720\" "
              "w:footer=\"720\" w:gutter=\"0\"/>"));
    CHECK_FALSE(has(saved("<w:type w:val=\"nextPage\"/>"), "w:pgMar"));
}

TEST_CASE("docx: the check before a save compares headers, footers, notes and comments") {
    const Document document = read(zipOf(fullDocx())).document;
    const std::string file = write(document).file;
    CHECK(verified(document, file) == "");
    for (const std::string name :
         {"word/header1.xml", "word/footer1.xml", "word/notes.xml", "word/comments.xml"}) {
        CAPTURE(name);
        OpcPackage package = packageOf(file);
        std::string xml = partOf(package, name);
        xml.insert(xml.rfind("</w:p>"), "<w:r><w:t>more</w:t></w:r>");
        const auto bytes = bytesOf(xml);
        const std::string type = package.find(name)->contentType;
        REQUIRE(package.setPart(name, type, {bytes.begin(), bytes.end()}).ok());
        MemorySink sink;
        REQUIRE(package.write(sink).ok());
        std::string other;
        for (const std::byte each : sink.bytes())
            other += static_cast<char>(each);
        CHECK(verified(document, other) == "the file that was written is wrong: its text is another one: ");
    }
}

TEST_CASE("docx writer: copies of drawings and controls get IDs of their own") {
    const std::string wp = "http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing";
    const std::string shape =
        "<w:r><w:drawing><wp:inline xmlns:wp=\"" + wp +
        "\"><wp:extent cx=\"9\" cy=\"9\"/><wp:docPr id=\"5\" name=\"A\"/></wp:inline></w:drawing></w:r>";
    const auto control = [](const std::string& inside) {
        return "<w:sdt><w:sdtPr><w:id w:val=\"7\"/></w:sdtPr><w:sdtContent>" + inside +
               "</w:sdtContent></w:sdt>";
    };
    const std::string line = "<w:p>" + shape + control("<w:r><w:t>x</w:t></w:r>") + "</w:p>";
    const std::string all = line + line + control("<w:p/>") + control("<w:p/>");
    const std::string xml = partOf(write(read(docx(all)).document).file, "word/document.xml");
    const auto idsAfter = [&](std::string_view start) {
        std::vector<std::string> found;
        for (std::size_t at = xml.find(start); at != std::string::npos; at = xml.find(start, at + 1))
            found.push_back(
                xml.substr(at + start.size(), xml.find('"', at + start.size()) - at - start.size()));
        return found;
    };
    const std::vector<std::string> drawings = idsAfter("<wp:docPr id=\"");
    REQUIRE(drawings.size() == 2);
    CHECK(drawings[0] == "5"); // the first one keeps its own
    CHECK(drawings[1] != "5");
    const std::vector<std::string> controls = idsAfter("<w:sdtPr><w:id w:val=\"");
    REQUIRE(controls.size() == 4);
    CHECK(controls[0] == "7");
    CHECK(std::set<std::string>(controls.begin(), controls.end()).size() == 4);
}

TEST_CASE("docx writer: comments keep the IDs and times that newer versions of Word gave them") {
    const auto comment = [](const std::string& id) {
        return "<w:comment w:id=\"" + id +
               "\" w:author=\"A\" w:date=\"2026-01-02T03:04:05Z\"><w:p w14:paraId=\"0000000" + id +
               "\"><w:r><w:t>c</w:t></w:r></w:p></w:comment>";
    };
    const std::string line =
        "<w:p><w:r><w:t>x</w:t></w:r><w:r><w:commentReference w:id=\"1\"/></w:r><w:r><w:commentReference "
        "w:id=\"2\"/></w:r></w:p>";
    const Document opened =
        read(docx(line, {comments(comment("1") + comment("2")),
                         ids("<c:commentId c:paraId=\"00000001\" c:durableId=\"2C9A0001\"/><c:commentId "
                             "c:paraId=\"00000002\" c:durableId=\"2C9A0002\"/>"),
                         extensible("<c:commentExtensible c:durableId=\"2C9A0001\" "
                                    "c:dateUtc=\"2026-01-02T01:04:05Z\"/>")}))
            .document;
    const Written written = write(opened);
    const std::string known = partOf(written.file, "word/commentsIds.xml");
    CHECK(has(known, "paraId=\"00000001\" w16cid:durableId=\"2C9A0001\"/>"));
    CHECK(has(known, "paraId=\"00000002\" w16cid:durableId=\"2C9A0002\"/>"));
    const std::string times = partOf(written.file, "word/commentsExtensible.xml");
    CHECK(has(times, "durableId=\"2C9A0001\" w16cex:dateUtc=\"2026-01-02T01:04:05Z\"/>"));
    CHECK(has(times, "durableId=\"2C9A0002\"/>")); // no time in UTC is known of it
    // A new file gets these parts, too.
    const std::string other = write(withoutPackage(opened)).file;
    CHECK(has(partOf(other, "word/commentsIds.xml"), "durableId=\"2C9A0002\"/>"));
    CHECK(has(partOf(other, "word/commentsExtensible.xml"), "dateUtc=\"2026-01-02T01:04:05Z\"/>"));
    const Document again = read(written.file).document;
    REQUIRE(again.comments->all().size() == 2);
    CHECK(again.comments->all()[0].docxDurableId == "2C9A0001");
    CHECK(again.comments->all()[0].dateText == "2026-01-02T01:04:05Z");
    CHECK(again.comments->all()[1].docxDurableId == "2C9A0002");
}

TEST_CASE("docx writer: a move of whole paragraphs ends behind the last of them") {
    const auto range = [](const std::string& kind, const std::string& id) {
        return "<w:" + kind + "RangeStart w:id=\"" + id +
               "\" w:author=\"A\" w:date=\"2026-01-02T03:04:05Z\" w:name=\"m\"/>";
    };
    const auto lines = [](const std::string& kind, const std::string& start) {
        const std::string change = " w:id=\"9\" w:author=\"A\" w:date=\"2026-01-02T03:04:05Z\"";
        const auto one = [&](const std::string& before, const std::string& text) {
            return "<w:p><w:pPr><w:rPr><w:" + kind + change + "/></w:rPr></w:pPr>" + before + "<w:" + kind +
                   change + "><w:r><w:t>" + text + "</w:t></w:r></w:" + kind + "></w:p>";
        };
        return one(start, "one") + one("", "two");
    };
    const std::string between = "<w:p><w:r><w:t>stays</w:t></w:r></w:p>";
    const Document opened =
        read(docx(lines("moveFrom", range("moveFrom", "1")) + "<w:moveFromRangeEnd w:id=\"1\"/>" + between +
                  lines("moveTo", range("moveTo", "2")) + "<w:moveToRangeEnd w:id=\"2\"/>" + between))
            .document;
    const std::string xml = partOf(write(opened).file, "word/document.xml");
    for (const std::string kind : {"moveFrom", "moveTo"}) {
        CAPTURE(kind);
        const std::size_t start = xml.find("<w:" + kind + "RangeStart ");
        const std::size_t end = xml.find("<w:" + kind + "RangeEnd ");
        REQUIRE(end != std::string::npos);
        CHECK(xml.find("<w:" + kind + "RangeStart ", start + 1) == std::string::npos); // one for all
        CHECK(start < xml.find("one", start));
        CHECK(xml.find("two", start) < end);
        const std::size_t behind = xml.find("</w:p>", xml.find("two", start));
        CHECK(behind < end);
        CHECK(end < xml.find("<w:p>", behind)); // not in the next paragraph
        CHECK(end < xml.find("stays", start));
    }
    CHECK(differenceOf(canonical(read(write(opened).file).document), canonical(opened)) == "");
}

TEST_CASE("docx: whatever a sink or a source throws is an error, not the end of the program") {
    struct Broken : ByteSink, ByteSource {
        Result<void> write(std::span<const std::byte> /*bytes*/) override {
            throw std::runtime_error("no disk");
        }
        Result<std::size_t> read(std::uint64_t /*offset*/, std::span<std::byte> /*into*/) override {
            throw std::runtime_error("no disk");
        }
    } broken;
    const Document document = defaultDocument(PageSize::Letter);
    const auto written = DocxExporter().write(document, {}, broken, {});
    REQUIRE_FALSE(written.ok());
    CHECK(written.error().message == "no disk");
    const auto checked = verifyDocx(document, broken, {});
    REQUIRE_FALSE(checked.ok());
    CHECK(checked.error().message == "no disk");
}

TEST_CASE("docx writer: the range of a move without a date has one, as the format requires") {
    const auto half = [](const std::string& kind, const std::string& id) {
        return "<w:" + kind + "RangeStart w:id=\"" + id + "\" w:author=\"A\" w:name=\"m\"/><w:" + kind +
               " w:id=\"9\" w:author=\"A\"><w:r><w:t>x</w:t></w:r></w:" + kind + "><w:" + kind +
               "RangeEnd w:id=\"" + id + "\"/>";
    };
    const Document opened =
        read(docx("<w:p>" + half("moveFrom", "1") + half("moveTo", "2") + "</w:p>")).document;
    const std::string xml = partOf(write(opened).file, "word/document.xml");
    for (const std::string kind : {"moveFrom", "moveTo"}) {
        CAPTURE(xml, kind);
        const std::size_t start = xml.find("<w:" + kind + "RangeStart ");
        REQUIRE(start != std::string::npos);
        CHECK(has(xml.substr(start, xml.find('>', start) - start), "w:date=\"1970-01-01T00:00:00Z\""));
        const std::size_t change = xml.find("<w:" + kind + " ");
        CHECK_FALSE(has(xml.substr(change, xml.find('>', change) - change), "w:date")); // may be missing here
    }
}

TEST_CASE("docx writer: the range of a move has the local time of the move") {
    const std::string times = " w:author=\"A\" w:date=\"2024-05-01T10:00:00Z\"";
    const auto half = [&](const std::string& kind, const std::string& id) {
        return "<w:" + kind + "RangeStart w:id=\"" + id + "\"" + times + " w:name=\"m\"/><w:" + kind +
               " w:id=\"9\"" + times +
               " xmlns:w16du=\"http://schemas.microsoft.com/office/word/2023/wordml/word16du\" "
               "w16du:dateUtc=\"2024-05-01T17:00:00Z\"><w:r><w:t>x</w:t></w:r></w:" +
               kind + "><w:" + kind + "RangeEnd w:id=\"" + id + "\"/>";
    };
    const Document opened =
        read(docx("<w:p>" + half("moveFrom", "1") + half("moveTo", "2") + "</w:p>")).document;
    const std::string xml = partOf(write(opened).file, "word/document.xml");
    for (const std::string name : {"moveFromRangeStart", "moveToRangeStart", "moveFrom", "moveTo"}) {
        CAPTURE(xml, name);
        const std::size_t start = xml.find("<w:" + name + " ");
        REQUIRE(start != std::string::npos);
        CHECK(has(xml.substr(start, xml.find('>', start) - start), "w:date=\"2024-05-01T10:00:00Z\""));
    }
}

TEST_CASE("docx: a color of the theme without the color itself is still there after a save") {
    const Document opened =
        read(docx("<w:p><w:r><w:rPr><w:color w:themeColor=\"accent2\"/></w:rPr><w:t>x</w:t></w:r></w:p>"))
            .document;
    const Written written = write(opened);
    CHECK(has(partOf(written.file, "word/document.xml"), "w:themeColor=\"accent2\""));
    CHECK(linesOf(written.report) == Lines{});
    CHECK(verified(opened, written.file) == "");
}

TEST_CASE("docx writer: new IDs of changes are above those in content that is only kept") {
    const std::string kept =
        "<w:p><w:r><w:pict><w:txbxContent><w:p><w:ins w:id=\"41\" w:author=\"A\"/><w:sdt><w:sdtPr><w:id "
        "w:val=\"3\"/></w:sdtPr></w:sdt></w:p></w:txbxContent></w:pict></w:r></w:p>";
    const std::string bookmark =
        "<w:p><w:bookmarkStart w:id=\"0\" w:name=\"b\"/><w:bookmarkEnd w:id=\"0\"/></w:p>";
    const std::string xml = partOf(write(read(docx(bookmark + kept)).document).file, "word/document.xml");
    CHECK(has(xml, "<w:bookmarkStart w:id=\"42\""));
}

TEST_CASE("docx: the check before a save finds that something would be lost when the file is opened") {
    const std::string unused = "<w:footnote w:id=\"77\"><w:p/></w:footnote>";
    const Document whole = read(docx(reference, {notes(noteOf("<w:r><w:t>a</w:t></w:r>"))})).document;
    const std::string file = write(whole).file;
    const std::string other = withInserted(file, "word/notes.xml", "</w:footnotes>", unused);
    CHECK(verified(whole, file) == "");
    CHECK(verified(whole, other) ==
          "the file that was written is wrong: something in it is lost when it is opened: w:footnote 77");
    CHECK(verified(withoutPackage(whole), other) != "");
    // That was so before, too.
    const Document old = read(docx(reference, {notes(noteOf("<w:r><w:t>a</w:t></w:r>") + unused)})).document;
    CHECK(verified(old, withInserted(write(old).file, "word/notes.xml", "</w:footnotes>", unused)) == "");
}

TEST_CASE("docx writer: the color of an underline stays where the file does not say which underline") {
    const std::string look = "<w:rPr><w:u w:color=\"CEBD0D\" w:themeColor=\"accent2\"/></w:rPr>";
    const Document opened = read(docx("<w:p><w:r>" + look + "<w:t>x</w:t></w:r></w:p>")).document;
    const Written written = write(opened);
    CHECK(has(partOf(written.file, "word/document.xml"), look));
    CHECK(differenceOf(canonical(read(written.file).document), canonical(opened)) == "");
}
