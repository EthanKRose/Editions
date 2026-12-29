#include "io/docx/docx_exporter.h"
#include "io/docx/docx_importer.h"
#include "io/text/text_exporter.h"
#include "io/text/text_importer.h"
#include "support/fields.h"
#include "support/text_files.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;
using namespace std::string_view_literals;

namespace {

ImportResult read(std::string_view file) { return readBy(TextImporter(), file); }
WrittenText write(const Document& document, const ExportContext& context = {}) {
    return writtenBy(TextExporter(), document, context);
}
std::string refusal(std::string_view file, const Limits& limits = {}) {
    return refusalBy(TextImporter(), file, limits);
}

std::vector<std::u16string> paragraphs(const Document& document) {
    std::vector<std::u16string> result;
    for (const Block& each : body(document))
        result.push_back(std::get<Ref<Paragraph>>(each)->text);
    return result;
}
using Lines = std::vector<std::u16string>;
using Lost = std::vector<std::string>;

// A default document with these blocks.
template <class... Blocks> Document plain(Blocks... blocks) {
    Document result = doc(std::move(blocks)...);
    const Document blank = defaultDocument(PageSize::Letter);
    result.styles = blank.styles;
    result.finalSection = blank.finalSection;
    return result;
}

std::string verified(const Document& document, std::string_view file) {
    MemorySource source(bytesOf(file));
    const auto result = verifyText(document, source, {});
    return result.ok() ? "" : result.error().message;
}

} // namespace

TEST_CASE("text file: each line is a paragraph") {
    CHECK(paragraphs(read("one\n\n two\tx").document) == Lines{u"one", u"", u" two\tx"});
    CHECK(paragraphs(read("one\n").document) == Lines{u"one", u""});
    CHECK(paragraphs(read("").document) == Lines{u""});
}

TEST_CASE("text file: what is not changed is saved as it was") {
    for (const std::string_view file :
         {""sv, "a"sv, "a\n"sv, "a\r\nb\r\n"sv, "a\rb\r"sv,
          "\xEF\xBB\xBF"
          "a\r\n"sv,
          "\xEF\xBB\xBF"sv, "gr\xC3\xBC\xC3\x9F \xF0\x9F\x98\x80\n\n"sv,
          "\xFF\xFE"
          "a\0\r\0\n\0\x3D\xD8\x00\xDE"sv,
          "\xFE\xFF\0a\0\n"sv, "\xFF\xFE"sv, "page one\n\fpage two\n"sv, "\xEF\xBB\xBF\xEF\xBB\xBFx"sv}) {
        CAPTURE(file);
        const ImportResult result = read(file);
        CHECK(result.report.items.empty());
        ExportContext context;
        context.form = result.form;
        const WrittenText again = write(result.document, context);
        CHECK(again.file == file);
        CHECK(again.lost == Lost{});
        CHECK(verified(result.document, again.file) == "");
    }
}

TEST_CASE("text file: bytes that are not UTF-8 are read as Windows-1252, and that is told") {
    const ImportResult result = read("caf\xE9 \x80 \x81\r\n");
    CHECK(paragraphs(result.document) == Lines{u"caf\u00E9 \u20AC \u0081", u""});
    CHECK(detailsOf(result.report) == Lost{"read as Windows-1252, to be saved as UTF-8"});
    CHECK(result.report.items[0].severity == LossSeverity::Approximated);
    ExportContext context;
    context.form = result.form;
    CHECK(write(result.document, context).file == "caf\xC3\xA9 \xE2\x82\xAC \xC2\x81\r\n");
}

TEST_CASE("text file: damaged UTF-16 is read as far as possible") {
    CHECK(paragraphs(read("\xFF\xFE"
                          "a\0\x3D\xD8"
                          "b"sv)
                         .document) == Lines{u"a\uFFFD\uFFFD"});
}

TEST_CASE("text file: characters that a document cannot hold are told as lost") {
    for (const auto& [file, count] :
         std::vector<std::pair<std::string_view, int>>{{"a\xEF\xBF\xBC b\xEF\xBF\xBF"sv, 2},
                                                       {"\xFF\xFE"
                                                        "a\0\x3D\xD8"
                                                        "b"sv,
                                                        2},
                                                       {"\xFE\xFF\0a\xDE\x00\0b"sv, 1}}) {
        const ImportResult result = read(file);
        CHECK(detailsOf(result.report) == Lost{"characters that a document cannot hold"});
        CHECK(result.report.items.at(0).severity == LossSeverity::Lost);
        CHECK(result.report.items.at(0).count == count);
    }
    CHECK(read("a\xEF\xBF\xBD").report.items.empty()); // which is in the file
}

TEST_CASE("text file: UTF-8 with a few broken bytes stays UTF-8") {
    const std::string much = std::string(1000, 'x') + "\xE6\x97\xA5";
    const ImportResult result = read(much + "\xFF\r\n");
    CHECK(paragraphs(result.document) == Lines{std::u16string(1000, u'x') + u"\u65E5\uFFFD", u""});
    CHECK(detailsOf(result.report) == Lost{"bytes that are not UTF-8"});
    CHECK(result.report.items.at(0).severity == LossSeverity::Lost);
    CHECK(paragraphs(read("\xEF\xBB\xBF" + much + "\xFF").document)[0].front() == u'x');
    const Lost other{"read as Windows-1252, to be saved as UTF-8"};
    CHECK(detailsOf(read(much + "\xFF\xFF").report) == other);                // more than 1 in 1,000
    CHECK(detailsOf(read(std::string(2000, 'x') + "\xE9 ").report) == other); // nothing says that it is UTF-8
}

TEST_CASE("text file: line ends of several kinds become those of most lines") {
    const ImportResult result = read("a\r\nb\r\nc\nd");
    CHECK(paragraphs(result.document) == Lines{u"a", u"b", u"c", u"d"});
    CHECK(result.form.lineEnding == LineEnding::CrLf);
    CHECK(detailsOf(result.report) == Lost{"line ends of several kinds, to be saved as one"});
}

TEST_CASE("text file: control characters are replaced, and that is told") {
    const ImportResult result = read("red: \x1B[31m, and a bell \a in a long line of ordinary text");
    CHECK(paragraphs(result.document)[0].starts_with(u"red: \uFFFD[31m, and a bell \uFFFD in"));
    CHECK(detailsOf(result.report) == Lost{"control characters"});
    CHECK(result.report.items[0].count == 2);
}

TEST_CASE("text file: what is no text is refused") {
    CHECK(refusal("a\0b"sv) == "it is not a text file");
    CHECK(refusal("\xFF\xFE\0\0a\0\0\0"sv) == "it is not a text file");
    CHECK(refusal("\x01\x02\x03\x04 some of it"sv) == "it is not a text file");
    CHECK(refusal("%PDF-1.7\nmore"sv) == "it is not a text file");
}

TEST_CASE("text file: the limits hold") {
    Limits limits;
    limits.textFile = 4;
    CHECK(refusal("12345", limits) == "the file: at most 4 bytes");
    limits = {};
    limits.document.blocks = 3;
    CHECK(refusal("a\nb\nc\nd", limits) == "paragraphs: at most 3");
    limits = {};
    limits.document.inlines = 3;
    CHECK(refusal("\f\f\f\f", limits) == "pieces of text: at most 3");
}

TEST_CASE("text file: a stopped read and write end") {
    std::stop_source stop;
    stop.request_stop();
    MemorySource source(bytesOf("a"));
    CHECK_FALSE(TextImporter().read(source, {}, stop.get_token()).ok());
    MemorySink sink;
    CHECK_FALSE(TextExporter().write(plain(p(u"a")), {}, sink, stop.get_token()).ok());
}

TEST_CASE("text file: tables, line breaks and fields become text") {
    Field number;
    number.spec = {FieldKind::Seq, u"SEQ Figure", u"Figure", false};
    number.cached = slice({r(u"7")});
    const Document document =
        plain(p({r(u"Figure "), obj(number), r(u"\nnext")}),
              table(row(cell(p(u"a"), p(u"b")), cell(p(u"c"))), row(cell(p()), cell(p(u"d")))), p(u"end"));
    const WrittenText written = write(document);
    CHECK(written.file == "Figure 1\nnext\na\nb\tc\n\td\nend");
    CHECK(written.lost == Lost{"fields, which stay as text", "tables, which become lines"});
    CHECK(verified(document, written.file) == "");
}

TEST_CASE("text file: each kind of thing that is lost is told once") {
    ParagraphProps listed;
    listed.numbering = NumId{1};
    Paragraph item = p(u"item");
    item.props = ref(listed);
    Paragraph centered = p({r(u"big", only(&RunProps::size, fromPoints(20))), r(u"bold", bold())});
    centered.props = ref(only(&ParagraphProps::alignment, Alignment::Center));
    Image image;
    image.blob = Blob({std::byte{1}});
    Piece link = r(u"site");
    link.run.link = ref(Link{u"https://a.example", {}, {}});
    Document document =
        plain(item, centered, p({obj(image), link, r(u"secret", only(&RunProps::hidden, true)), obj(image)}),
              story(StoryKind::Header, p(u"top")), story(StoryKind::Footer, p(u"bottom")));
    Numbering numbering;
    numbering.abstracts.push_back({AbstractNumId{1}, {{}}, {}, {}, {}});
    numbering.instances.push_back({NumId{1}, AbstractNumId{1}, {}});
    document.numbering = ref(numbering);
    SectionProps section = *document.finalSection;
    section.marginLeft = fromPoints(10);
    document.finalSection = ref(section);

    const WrittenText written = write(document);
    CHECK(written.file == "item\nbigbold\nsite");
    CHECK(written.lost == Lost{"headers and footers", "page setup", "numbers and bullets of lists",
                               "formatting of paragraphs", "formatting of text", "hidden text", "pictures",
                               "addresses of links"});
}

TEST_CASE("text file: tracked changes are written as accepted") {
    RevisionMarks inserted, deleted;
    inserted.inserted = ChangeMark{};
    deleted.deleted = ChangeMark{};
    Piece in = r(u"new"), out = r(u"old");
    in.run.marks = ref(inserted);
    out.run.marks = ref(deleted);
    const Document document = plain(p({r(u"a "), in, out}));
    const WrittenText written = write(document);
    CHECK(written.file == "a new");
    CHECK(written.lost == Lost{"tracked changes, which are accepted"});
    CHECK(verified(document, written.file) == "");
}

TEST_CASE("text file: other styles than those of a new document are formatting") {
    CHECK(write(doc(p(u"a"))).lost == Lost{"page setup", "formatting of text"});
}

TEST_CASE("text file: the check finds another text") {
    CHECK(verified(plain(p(u"a")), "b") == "the written file does not have the text of the document");
}

TEST_CASE("text file: a large file takes no long time") {
    std::string file;
    while (file.size() < 5'000'000)
        file += "a line of text\n\n";
    const auto start = std::chrono::steady_clock::now();
    CHECK(body(read(file).document).size() == 625'001);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{30});
}

TEST_CASE("text file: a new document that was a .docx file meanwhile loses nothing") {
    for (const PageSize size : {PageSize::A4, PageSize::Letter}) {
        const Document document = readBy(TextImporter(defaultDocument(size)), "one\n").document;
        const std::string file = writtenBy(DocxExporter(), document).file;
        CHECK(writtenBy(TextExporter(), readBy(DocxImporter(), file).document).lost.empty());
    }
}

TEST_CASE("text file: signs are the characters that they show, or are told as lost") {
    const auto sign = [](char16_t code, const std::u16string& font) {
        return r(std::u16string(1, code), only(&RunProps::symbolFont, font));
    };
    const WrittenText known =
        write(plain(p({sign(u'\uF0FC', u"Wingdings"), sign(u'\uF061', u"Symbol"), r(u"a")})));
    CHECK(known.file == "\u2713\u03B1a");
    CHECK(known.lost.empty());
    const Document document = plain(p({sign(u'\uF0FC', u"Webdings")}));
    const WrittenText unknown = write(document);
    CHECK(unknown.lost == Lost{"signs that only their own font has"});
    CHECK(verified(document, unknown.file) == "");
}

TEST_CASE("text file: fields have the pages of the finished layout") {
    const Document document = plain(p({r(u"x"), field(FieldKind::PageRef, u"PAGEREF a", u"a", u"1")}));
    ExportContext context;
    context.pageValues[{std::get<Ref<Paragraph>>(*body(document).begin())->id, 1}] = {u"77", false};
    const std::string file = write(document, context).file;
    CHECK(file == "x77");
    MemorySource source(bytesOf(file));
    CHECK(verifyText(document, source, {}, context).ok());
}
