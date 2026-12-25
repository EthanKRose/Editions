#include "core/derived/field_values.h"
#include "core/style/default_document.h"
#include "io/docx/docx_exporter.h"
#include "io/docx/part_writing.h"
#include "support/docx.h"
#include "support/docx_law.h"
#include "support/docx_out.h"
#include "support/full_docx.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;
using docx_law::canonical;

TEST_CASE("docx writer: a new document gives a file with everything that is needed and nothing personal") {
    const Document document = defaultDocument(PageSize::Letter);
    const Written written = write(document);
    CHECK(written.report.items.empty());
    const ImportResult again = read(written.file);
    CHECK(again.report.items.empty());
    CHECK(differenceOf(canonical(again.document), canonical(document)) == "");
    const OpcPackage package = packageOf(written.file);
    std::string names;
    for (const auto& [key, part] : package.parts())
        names += part.entry.name + " ";
    CHECK(names == "_rels/.rels docProps/app.xml docProps/core.xml word/_rels/document.xml.rels "
                   "word/document.xml word/settings.xml word/styles.xml ");
    CHECK(write(document).file == written.file);
}

TEST_CASE("docx writer: a contents list in the instruction of another field is there once") {
    const auto part = [](const std::string& type) {
        return "<w:r><w:fldChar w:fldCharType=\"" + type + "\"/></w:r>";
    };
    const std::string list = part("begin") + "<w:r><w:instrText>TOC</w:instrText></w:r>" + part("separate") +
                             "<w:r><w:t>one</w:t></w:r></w:p><w:p>" + part("end");
    const ImportResult first =
        read(docx("<w:p>" + part("begin") + "</w:p><w:p>" + list + "</w:p><w:p>" + part("end") + "</w:p>"));
    const Written written = write(first.document);
    CHECK(verified(first.document, written.file) == "");
    CHECK(differenceOf(canonical(first.document), canonical(read(written.file).document)) == "");
}

namespace {

// The attributes and the inside of the first such element of the main part.
std::string elementOf(const std::string& xml, const std::string& name) {
    const std::size_t start = xml.find("<" + name);
    if (start == std::string::npos)
        return "none";
    const std::size_t tag = xml.find('>', start) + 1;
    if (xml[tag - 2] == '/')
        return xml.substr(start, tag - start);
    return xml.substr(start, xml.find("</" + name + ">", start) - start);
}
std::string mainXml(const Document& document, const ExportContext& context = {}) {
    return partOf(write(document, context).file, "word/document.xml");
}

Document withParagraph(Paragraph paragraph) {
    Document document = defaultDocument(PageSize::Letter);
    paragraph.id = {1};
    return withBody(std::move(document), blocks(std::move(paragraph)));
}

Image picture() {
    const std::string file = pngFile();
    const auto bytes = bytesOf(file);
    Image image;
    image.blob = Blob({bytes.begin(), bytes.end()});
    image.width = 25400;
    image.height = 12700;
    image.altText = u"a <dot>";
    return image;
}

} // namespace

TEST_CASE("docx writer: pictures are there once, new or changed") {
    Image floating = picture();
    floating.layout = FloatLayout{};
    floating.layout->wrap = WrapMode::Tight;
    floating.layout->horizontal = {FloatOrigin::Margin, 0, FloatAlignment::End};
    floating.layout->vertical = {FloatOrigin::Page, 12700, {}};
    floating.crop = {1000, -2000, 0, 5};
    const Document start = withParagraph(p({obj(picture()), r(u"x"), obj(floating)}));
    const Written written = write(start);
    CHECK(linesOf(written.report) == Lines{});
    const OpcPackage package = packageOf(written.file);
    CHECK(package.find("word/media/image1.png") != nullptr);
    CHECK(package.find("word/media/image2.png") == nullptr);
    const Document opened = read(written.file).document;
    CHECK(differenceOf(canonical(opened), canonical(start)) == "");

    // Each change on its own, in the kept drawing or in a new one around the same picture.
    const std::vector<std::function<void(Image&)>> changes{
        [](Image& image) { image.width = 2 * image.width; }, [](Image& image) { image.altText = u"other"; },
        [](Image& image) { image.crop.left = 7; },
        [](Image& image) { image.layout = image.layout ? ImageLayout() : ImageLayout(FloatLayout{}); },
        [](Image& image) {
            image.blob = Blob({std::byte{'G'}, std::byte{'I'}, std::byte{'F'}, std::byte{'8'}});
        }};
    for (std::size_t i = 0; i < changes.size(); ++i)
        for (const std::size_t which : {0U, 1U}) {
            CAPTURE(i, which);
            Paragraph paragraph = get<Paragraph>(body(opened), 0);
            Image image = *std::get<Ref<Image>>(paragraph.objects.at(which));
            changes.at(i)(image);
            paragraph.objects.at(which) = ref(image);
            const Document changed = withBody(opened, blocks(paragraph));
            const Written again = write(changed);
            CHECK(verified(changed, again.file) == "");
            const Document result = read(again.file).document;
            const Image& now = *std::get<Ref<Image>>(get<Paragraph>(body(result), 0).objects.at(which));
            CHECK(now.width == image.width);
            CHECK(now.altText == image.altText);
            CHECK(now.crop == image.crop);
            CHECK(now.layout == image.layout);
            CHECK(now.blob == image.blob);
        }
}

TEST_CASE("docx writer: the times of changes are local ones with the one in UTC beside them") {
    const auto xmlOf = [](const std::string& time, const std::string& kept) {
        RevisionInfo info{u"Ann", time, {}};
        if (!kept.empty())
            info.unknown.attributes = {{"", "w:date", kept, std::string(wordUri)}};
        Paragraph paragraph = p(u"x");
        paragraph.runs.front().marks = ref(RevisionMarks{ChangeMark{ref(info), {}}, {}, {}});
        const std::string tag = elementOf(mainXml(withParagraph(paragraph)), "w:ins");
        return tag.substr(0, tag.find('>'));
    };
    const std::string start = "<w:ins w:id=\"0\" w:author=\"Ann\"";
    CHECK(xmlOf("", "") == start);
    CHECK(xmlOf("yesterday", "") == start + " w:date=\"yesterday\" w16du:dateUtc=\"yesterday\"");
    CHECK(xmlOf("2026-01-02T03:04:05Z", "2026-01-02T03:04:05Z") ==
          start + " w:date=\"2026-01-02T03:04:05Z\"");
    CHECK(xmlOf("2026-01-02T03:04:05Z", "2026-01-02T05:04:05Z") ==
          start + " w:date=\"2026-01-02T05:04:05Z\" w16du:dateUtc=\"2026-01-02T03:04:05Z\"");
    const std::string local = localTimeOf("2026-01-02T03:04:05Z"); // of this computer, whatever that is
    CHECK(local.size() == 20);
    CHECK(xmlOf("2026-01-02T03:04:05Z", "") == std::string(start)
                                                   .append(" w:date=\"")
                                                   .append(local)
                                                   .append("\" w16du:dateUtc=\"2026-01-02T03:04:05Z\""));
    CHECK(localTimeOf("2026-13-02T03:04:05Z") == "2026-13-02T03:04:05Z");
    CHECK(localTimeOf("2026-01-02T25:04:05Z") == "2026-01-02T25:04:05Z");
}

TEST_CASE("docx writer: fields show what they show in the window") {
    Field page;
    page.spec = {FieldKind::Ref, u"REF there", u"there", false};
    page.cached = slice({r(u"old", bold())});
    Document document = withParagraph(p({r(u"see "), obj(page), r(u"target")}));
    AnchorPayload name;
    name.name = u"there";
    document.anchors = ref(AnchorTable({{{{1}, AnchorKind::Bookmark, {{1}, 5}, {{1}, 11}}, ref(name)}}));
    REQUIRE(validate(document).empty());
    ExportContext context;
    context.fields = computeFieldValues(document);
    REQUIRE(context.fields.find({1}, 4) != nullptr);
    const std::string xml = mainXml(document, context);
    CHECK(xml.find("old") == std::string::npos);
    CHECK(xml.find(
              "<w:r><w:rPr><w:b/></w:rPr><w:t>target</w:t></w:r><w:r><w:fldChar w:fldCharType=\"end\"/>") !=
          std::string::npos);
    CHECK(mainXml(document).find("<w:t>old</w:t>") != std::string::npos); // nobody knows better
}

TEST_CASE("docx writer: a link over the edge of a control is two links, and spaces at the ends stay") {
    const Ref<Link> link = ref(Link{u"https://example.org/ab", {}, {}});
    Paragraph paragraph = p({r(u"ab "), r(u" cd", bold())});
    for (Run& run : paragraph.runs)
        run.link = link;
    Document document = withParagraph(paragraph);
    AnchorPayload control;
    control.xml = ref(OpaqueXml{"<w:sdt><w:sdtContent/></w:sdt>", {{"w", std::string(wordUri)}}, {}, {}, {}});
    Document inside = document;
    inside.anchors = ref(AnchorTable({{{{1}, AnchorKind::InlineWrapper, {{1}, 1}, {{1}, 2}}, ref(control)}}));
    CHECK(differenceOf(canonical(read(write(inside).file).document), canonical(inside)) == "");
    Paragraph half = paragraph;
    half.runs.back().link = nullptr;
    Document across = withParagraph(half);
    across.anchors = ref(AnchorTable({{{{1}, AnchorKind::InlineWrapper, {{1}, 1}, {{1}, 5}}, ref(control)}}));
    const Document again = read(write(across).file).document;
    const Paragraph& now = get<Paragraph>(body(again), 0);
    CHECK(now.text == u"ab  cd");
    CHECK(now.runs.at(0).link != now.runs.at(1).link);
    CHECK(now.runs.at(0).link->url == link->url);
    CHECK(now.runs.at(1).link->url == link->url);
}

TEST_CASE("docx writer: an address with characters that no address may have is one that Word opens") {
    Paragraph paragraph = p(u"x");
    paragraph.runs.front().link = ref(Link{u"https://example.org/a b\"<\u00E9>%20", {}, {}});
    const Document opened = read(write(withParagraph(paragraph)).file).document;
    CHECK(get<Paragraph>(body(opened), 0).runs.front().link->url ==
          u"https://example.org/a%20b%22%3C\u00E9%3E%20");
}

TEST_CASE("docx writer: tables that touch get an empty paragraph between them, and that is reported") {
    Document document = defaultDocument(PageSize::Letter);
    const auto one = [](std::uint64_t id) {
        Paragraph inside = p(u"cell");
        inside.id = {id};
        Cell box = cell(inside);
        box.id = {id + 1};
        Row line = row(box);
        line.id = {id + 2};
        Table result = table(line);
        result.id = {id + 3};
        return result;
    };
    Paragraph end = p();
    end.id = {30};
    document = withBody(document, blocks(one(10), one(20), end));
    REQUIRE(validate(document).empty());
    const Written written = write(document);
    CHECK(linesOf(written.report) == Lines{"Approximated Repaired w:tbl w:tbl"});
    CHECK(verified(document, written.file) == "");
    const Document again = read(written.file).document;
    CHECK(body(again).size() == 4);
    CHECK(get<Paragraph>(body(again), 1).text.empty());
}

TEST_CASE("docx writer: a write that is cancelled or has nowhere to go gives an error") {
    const Document document = defaultDocument(PageSize::Letter);
    std::stop_source stop;
    stop.request_stop();
    MemorySink sink;
    CHECK_FALSE(DocxExporter().write(document, {}, sink, stop.get_token()).ok());
    CHECK(sink.bytes().empty());
    struct Full : ByteSink {
        Result<void> write(std::span<const std::byte> /*bytes*/) override {
            return Error{ErrorCode::InvalidArgument, "the disk is full", {}};
        }
    } full;
    const auto result = DocxExporter().write(document, {}, full, {});
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().message == "the disk is full");
}

TEST_CASE("docx: the check before a save finds a file that is damaged or says something else") {
    const Document document = withParagraph(p(u"the text"));
    const std::string file = write(document).file;
    CHECK(verified(document, file) == "");
    CHECK(verified(withParagraph(p(u"the test")), file) ==
          "the file that was written is wrong: its text is another one: ");
    CHECK(verified(document, file.substr(0, file.size() / 2)) != "");
    std::string flipped = file;
    ++flipped[file.size() / 2];
    CHECK(verified(document, flipped) != "");

    const auto with = [&](std::string_view old, std::string_view now) {
        OpcPackage package = packageOf(file);
        std::string xml = partOf(package, "word/document.xml");
        xml.replace(xml.find(old), old.size(), now);
        const auto bytes = bytesOf(xml);
        REQUIRE(
            package.setPart("word/document.xml", std::string(mainType), {bytes.begin(), bytes.end()}).ok());
        MemorySink sink;
        REQUIRE(package.write(sink).ok());
        return std::string(reinterpret_cast<const char*>(sink.bytes().data()), sink.bytes().size()); // NOLINT
    };
    CHECK(verified(document, with("the text", "the text")) == "");
    CHECK(verified(document, with("the text", "the text\x01")).find("forbids") != std::string::npos);
    CHECK(verified(document, with("the text", "the text&#x1;")).find("forbids") != std::string::npos);
    CHECK(
        verified(document, with("<w:p>", "<w:p><w:hyperlink r:id=\"rId77\"/>")).find("rId77 leads nowhere") !=
        std::string::npos);
    CHECK(verified(document, with("<w:p>", "<w:p><w:hyperlink r:id=\"rId1\"/>")).find("rId1 leads nowhere") !=
          std::string::npos); // to another kind of part
}

TEST_CASE("docx writer: what stood in a wrong place stays there and does not become text") {
    // In a paragraph and not in a run; a paragraph with a field in a paragraph; parts that are something
    // else.
    const std::string field = "<w:r><w:fldChar w:fldCharType=\"begin\"/><w:t>f</w:t></w:r>";
    const Document opened = read(docx("<w:p><w:t>a</w:t><w:tab/><w:p>" + field +
                                      "</w:p><w:r><w:r><w:t>x</w:t></w:r></w:r></w:p>"))
                                .document;
    const Written written = write(opened);
    CHECK(verified(opened, written.file) == "");
    CHECK(partOf(written.file, "word/document.xml")
              .find("<w:t>a</w:t><w:tab/><w:p>" + field + "</w:p><w:r><w:r><w:t>x</w:t></w:r></w:r></w:p>") !=
          std::string::npos);

    std::vector<RawEntry> entries = fullDocx();
    entryNamed(entries, "word/notes.xml").packed = "<other/>";
    const Document other = read(zipOf(entries)).document;
    const Written again = write(other);
    CHECK(verified(other, again.file) == "");
    CHECK(partOf(again.file, "word/notes.xml") == "<other/>");
}

TEST_CASE("docx writer: the old properties of a changed cell have the merge of now") {
    const Document opened =
        read(docx("<w:tbl><w:tblPr/><w:tblGrid><w:gridCol w:w=\"100\"/><w:gridCol "
                  "w:w=\"100\"/></w:tblGrid><w:tr><w:tc>"
                  "<w:tcPr><w:gridSpan w:val=\"2\"/><w:vMerge w:val=\"restart\"/><w:noWrap/><w:tcPrChange "
                  "w:id=\"1\" "
                  "w:author=\"A\"><w:tcPr><w:gridSpan "
                  "w:val=\"1\"/><w:vAlign "
                  "w:val=\"center\"/></w:tcPr></w:tcPrChange></w:tcPr><w:p/></w:tc></w:tr></w:tbl>"
                  "<w:p/>"))
            .document;
    CHECK(elementOf(mainXml(opened), "w:tcPrChange")
              .find("<w:tcPr><w:gridSpan w:val=\"2\"/><w:vMerge w:val=\"restart\"/><w:vAlign "
                    "w:val=\"center\"/>") != std::string::npos);
}

TEST_CASE("docx writer: a changed setting is written among the others, which stay") {
    const std::string start = "<w:settings xmlns:w=\"" + std::string(wordUri) + "\" xmlns:x=\"urn:x\">";
    const std::string zoom = "<w:zoom w:percent=\"90\"/>";
    const std::string notes = "<w:footnotePr><w:footnote w:id=\"-1\"/></w:footnotePr>";
    const std::string rest =
        "<w:compat><w:compatSetting w:name=\"n\" w:val=\"14\"/></w:compat><x:own a=\"1\"/>";
    const auto with = [&](const std::string& own, const std::string& after) {
        return start + zoom + own + "<w:characterSpacingControl w:val=\"doNotCompress\"/>" + after + rest +
               "</w:settings>";
    };
    std::vector<RawEntry> entries = fullDocx();
    entryNamed(entries, "word/settings.xml").packed = with("<w:defaultTabStop w:val=\"720\"/>", notes);
    Document document = read(zipOf(entries)).document;
    DocSettings settings = *document.settings;
    settings.trackChanges = settings.evenAndOddHeaders = true;
    settings.defaultTabStop = Emu{1270} * 635; // twips
    settings.footnotes.start = 3;
    document.settings = ref(settings);
    const Written written = write(document);
    const std::string xml = partOf(written.file, "word/settings.xml");
    CHECK(xml.substr(xml.find("<w:settings")) ==
          with("<w:trackRevisions/><w:defaultTabStop w:val=\"1270\"/><w:evenAndOddHeaders/>",
               "<w:footnotePr><w:numStart w:val=\"3\"/><w:footnote w:id=\"-1\"/></w:footnotePr>"));
    CHECK(*read(written.file).document.settings == *document.settings);
}
