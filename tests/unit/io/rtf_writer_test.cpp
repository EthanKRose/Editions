#include "core/derived/list_labels.h"
#include "io/rtf/rtf_exporter.h"
#include "support/fields.h"
#include "support/rtf.h"
#include "support/text_files.h"

#include <algorithm>

using namespace de;
using namespace de::test;

namespace {

bool has(const std::string& file, std::string_view text) { return file.find(text) != std::string::npos; }

Slice sliceOf(Document document, bool isOpen) {
    Slice result;
    result.content = std::move(document);
    result.openEnd = isOpen;
    return result;
}

Slice readBack(const std::string& file) {
    MemorySource source(bytesOf(file));
    auto result = readRtfSlice(source, defaultDocument(PageSize::A4), {});
    REQUIRE(result.ok());
    return std::move(result).value().slice;
}

bool verifies(const Document& document, const std::string& file) {
    MemorySource source(bytesOf(file));
    return verifyRtf(document, source, {}).ok();
}

} // namespace

TEST_CASE("rtf writer: ASCII only, with a sign for programs that know no Unicode") {
    const WrittenText written = writtenBy(RtfExporter(), doc(p(u"a{b}\\c\u00E9\u4E2D\U0001F600")));
    CHECK(has(written.file, R"( a\{b\}\\c\u233?\u20013?\u-10179?\u-8704?})"));
    CHECK(std::ranges::all_of(written.file, [](char c) { return c == '\n' || (c >= ' ' && c <= '~'); }));
    CHECK(written.lost.empty());
}

TEST_CASE("rtf writer: each kind of loss is told once") {
    const Document document =
        doc(opaque(), p(u"a"), opaque(), table(row(cell(table(row(cell(p(u"b")))), p()))),
            table(row(cell(table(row(cell(p(u"c")))), p()))), p(u"d"));
    const WrittenText written = writtenBy(RtfExporter(), document);
    CHECK(std::ranges::count(written.lost, "content that Editions keeps but does not know") == 1);
    CHECK(std::ranges::count(written.lost, "tables in tables, which become lines") == 1);
    CHECK(std::ranges::count(written.lost, "tables without a line between them") == 1);
    CHECK(written.lost.size() == 3);
    const std::string text = shown(readRtf(written.file).document);
    CHECK((has(text, "b") && has(text, "c") && has(text, "d")));
}

TEST_CASE("rtf writer: a piece for the clipboard shows nothing that was not copied") {
    const Document document = doc(p({r(u"seen"), r(u"hidden", only(&RunProps::hidden, true)),
                                     deleted(r(u"deleted")), r(u"end", bold())}));
    const std::string file = rtfOf(sliceOf(document, true));
    CHECK((has(file, "seen") && has(file, "end") && has(file, "\\b")));
    for (const char* each :
         {"hidden", "deleted", "heading", "\\info", "\\paperw", "\\defchp", "\\listtable"}) {
        INFO(each);
        CHECK_FALSE(has(file, each));
    }
}

TEST_CASE("rtf writer: a piece for the clipboard keeps whether its last paragraph was complete") {
    for (const bool isOpen : {true, false}) {
        const Slice read = readBack(rtfOf(sliceOf(doc(p(u"one"), p(u"two")), isOpen)));
        CHECK(shown(read.content) == "one\ntwo\n");
        CHECK(read.openEnd == isOpen);
    }
}

TEST_CASE("rtf writer: a file with another text is found before it replaces the old one") {
    const Document document = doc(p(u"one"), p(u"two"));
    const std::string file = writtenBy(RtfExporter(), document).file;
    CHECK(verifies(document, file));
    CHECK_FALSE(verifies(doc(p(u"one"), p(u"twx")), file));
    CHECK_FALSE(verifies(doc(p(u"one")), file));
    CHECK_FALSE(verifies(document, file.substr(0, file.find("two"))));
    CHECK_FALSE(verifies(document, ""));
}

TEST_CASE("rtf writer: formatting that is only kept is told, wherever it is") {
    const auto unknown = [](const std::string& name) {
        UnknownProps result;
        result.elements.push_back({"<w:" + name + " w:val=\"1\"/>", {}, {}, {}, {}});
        return result;
    };
    // With something of this name in each kind of place, one after the other.
    const auto documents = [&unknown](const std::string& name) {
        std::vector<Document> result;
        Paragraph paragraph = p(u"a");
        ParagraphProps frame;
        frame.unknown = unknown(name);
        paragraph.props = ref(frame);
        result.push_back(doc(paragraph));
        SectionProps page = *defaultDocument(PageSize::A4).finalSection;
        page.unknown = unknown(name);
        result.push_back(doc(p(u"a")));
        result.back().finalSection = ref(page);
        DocSettings settings;
        settings.unknown = unknown(name);
        result.push_back(doc(p(u"a")));
        result.back().settings = ref(settings);
        for (int i = 0; i < 3; ++i) {
            Cell one = cell(p(u"a"));
            CellProps ofCell;
            if (i == 0)
                ofCell.unknown = unknown(name);
            one.props = ref(ofCell);
            Row line = row(one);
            RowProps ofRow;
            if (i == 1)
                ofRow.unknown = unknown(name);
            line.props = ref(ofRow);
            Table all = table(line);
            TableProps ofTable;
            if (i == 2)
                ofTable.unknown = unknown(name);
            all.props = ref(ofTable);
            result.push_back(doc(all, p()));
        }
        return result;
    };
    const std::vector<std::string> told{"formatting that Editions keeps but does not know"};
    for (const Document& each : documents("framePr"))
        CHECK(writtenBy(RtfExporter(), each).lost == told);
    // Word writes these to nearly all files, and they do not show.
    for (const char* const usual : {"docGrid", "cnfStyle"})
        for (const Document& each : documents(usual))
            CHECK(writtenBy(RtfExporter(), each).lost.empty());
    // Of a section before the last one.
    Paragraph end = p(u"a");
    SectionProps page = *defaultDocument(PageSize::A4).finalSection;
    page.unknown = unknown("pgBorders");
    end.mark.sectionBreak = ref(page);
    CHECK(std::ranges::count(writtenBy(RtfExporter(), doc(end, p(u"b"))).lost, told.front()) == 1);
}

TEST_CASE("rtf writer: a sign keeps the font that it is from") {
    RunProps props = only(&RunProps::symbolFont, u"Wingdings");
    props.fontAscii = u"Georgia";
    props.bold = true;
    const Document document = doc(p({r(u"a", only(&RunProps::fontAscii, u"MT Extra")), r(u"\uF0FC", props),
                                     r(u"\uF020", only(&RunProps::symbolFont, u"MT Extra"))}));
    const WrittenText written = writtenBy(RtfExporter(), document);
    CHECK(written.lost.empty());
    CHECK(has(written.file, "\\fcharset2 Wingdings;"));
    CHECK((has(written.file, "\\fcharset0 MT Extra;") && has(written.file, "\\fcharset2 MT Extra;")));
    for (const Document& read :
         {readRtf(written.file).document, readBack(rtfOf(sliceOf(document, true))).content}) {
        REQUIRE(paragraphAt(read, 0)->text == u"a\uF0FC\uF020");
        CHECK((!lookAt(read, 0, 0).symbolFont && lookAt(read, 0, 0).fontAscii == u"MT Extra"));
        CHECK((lookAt(read, 0, 1).symbolFont == u"Wingdings" && lookAt(read, 0, 1).bold == true));
        CHECK(lookAt(read, 0, 1).fontAscii != u"Wingdings"); // what is typed there is no sign
        CHECK(lookAt(read, 0, 2).symbolFont == u"MT Extra");
    }
}

TEST_CASE("rtf writer: fields have the pages of the finished layout") {
    const Document document = doc(p({deleted(field(FieldKind::PageRef, u"PAGEREF b", u"b", u"1")), r(u"x"),
                                     field(FieldKind::PageRef, u"PAGEREF a", u"a", u"2"),
                                     field(FieldKind::PageRef, u"PAGEREF c", u"c", u"3")}));
    const BlockId id = paragraphAt(document, 0)->id;
    ExportContext context;
    context.pageValues[{id, 0}] = {u"71", false}; // of the one that is deleted
    context.pageValues[{id, 2}] = {u"72", false};
    const std::string file = writtenBy(RtfExporter(), document, context).file;
    CHECK(shown(readRtf(file).document) == "x723\n");
    MemorySource source(bytesOf(file));
    CHECK(verifyRtf(document, source, {}, context).ok());
}

TEST_CASE("rtf writer: each section says how the next one starts") {
    SectionProps next = *defaultDocument(PageSize::A4).finalSection, continuous = next;
    next.start = SectionStart::NextPage;
    continuous.start = SectionStart::Continuous;
    // The first two are the same object, as after a copy.
    const Ref<SectionProps> shared = ref(next), other = ref(continuous);
    std::vector<Paragraph> ends(4, p(u"a"));
    ends[0].mark.sectionBreak = ends[1].mark.sectionBreak = shared;
    ends[2].mark.sectionBreak = other;
    Document document = doc(ends[0], ends[1], ends[2], ends[3]);
    document.finalSection = shared;
    const std::string file = writtenBy(RtfExporter(), document).file;
    const auto startAfter = [&](std::size_t number) {
        std::size_t at = 0;
        for (std::size_t i = 0; i < number; ++i)
            at = file.find("\\sectd", at) + 6;
        return file.substr(at, file.find('\n', at) - at);
    };
    CHECK(startAfter(1).empty());
    CHECK(startAfter(2) == "\\sbknone");
    CHECK(startAfter(3).empty());
}

TEST_CASE("rtf writer: a list keeps its numbers when it does not define all levels") {
    const auto labelsOf = [](const Document& document) {
        std::vector<std::u16string> result;
        for (const ListLabel& each : computeListLabels(document))
            if (!each.text.empty())
                result.push_back(each.text);
        return result;
    };
    // Only the first level is there, so the paragraph at the third one has no number and counts for none.
    const std::string tables = R"({\*\listtable{\list{\listlevel\levelnfc0{\leveltext\'02\'00.;}}\listid7}})"
                               R"({\*\listoverridetable{\listoverride\listid7\ls1}})";
    const Document first = readRtf(rtf(R"(\ls1\ilvl2 a\par\ilvl0 b\par)", tables)).document;
    CHECK(labelsOf(first) == std::vector<std::u16string>{u"1."});
    const std::string once = writtenBy(RtfExporter(), first).file;
    CHECK(labelsOf(readRtf(once).document) == labelsOf(first));
    CHECK(writtenBy(RtfExporter(), readRtf(once).document).file == once);

    // Only the second level is there, and shows the number of the first one.
    Document second = first;
    Numbering numbering = *first.numbering;
    NumberingLevel& level = numbering.abstracts.front().levels.front();
    level.level = 1;
    level.text = u"%1.%2";
    second.numbering = std::make_shared<const Numbering>(std::move(numbering));
    ParagraphProps props = *paragraphAt(first, 1)->props;
    props.numberingLevel = 1;
    Paragraph paragraph = *paragraphAt(first, 1);
    paragraph.props = std::make_shared<const ParagraphProps>(std::move(props));
    second = withBody(second, blocks(std::make_shared<const Paragraph>(std::move(paragraph))));
    CHECK(labelsOf(second) == std::vector<std::u16string>{u"1.1"});
    CHECK(labelsOf(readRtf(writtenBy(RtfExporter(), second).file).document) == labelsOf(second));
}

TEST_CASE("rtf writer: a list level of the default style stays the same") {
    const Document document =
        readRtf(rtf(R"(\ls1 a)", R"({\stylesheet{\s5 Normal;}}{\*\listtable{\list{\listlevel\levelnfc0)"
                                 R"({\leveltext\'02\'00.;}\s5}\listid7}})"
                                 R"({\*\listoverridetable{\listoverride\listid7\ls1}})"))
            .document;
    CHECK(document.numbering->abstracts.at(0).levels.at(0).paragraphStyle == "Normal");
    const std::string once = writtenBy(RtfExporter(), document).file;
    CHECK(writtenBy(RtfExporter(), readRtf(once).document).file == once);
}
