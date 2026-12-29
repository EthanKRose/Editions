#include "io/rtf/rtf_exporter.h"
#include "support/rtf.h"
#include "support/text_files.h"

#include <chrono>
#include <string>

using namespace de;
using namespace de::test;

namespace {

std::string repeated(std::string_view text, std::size_t count) {
    std::string result;
    result.reserve(text.size() * count);
    for (std::size_t i = 0; i < count; ++i)
        result += text;
    return result;
}

std::string refusal(std::string_view file, const Limits& limits = {}) {
    const auto result = tryRtf(file, limits);
    REQUIRE_FALSE(result.ok());
    return result.error().message;
}

} // namespace

TEST_CASE("rtf limits: what is no RTF is refused") {
    CHECK_FALSE(tryRtf("").ok());
    CHECK_FALSE(tryRtf("plain text").ok());
    CHECK_FALSE(tryRtf("{\\rt").ok());
}

TEST_CASE("rtf limits: a file that ends too early gives what is there") {
    const std::string whole =
        rtf(R"({\b one\par}\trowd\cellx900\intbl two\cell\row{\pict\pngblip 89504e470d0a1a0a}three)");
    for (std::size_t length = 6; length < whole.size(); ++length) {
        const auto result = tryRtf(std::string_view(whole).substr(0, length));
        CAPTURE(length);
        REQUIRE(result.ok());
        CHECK(validate(result.value().document).empty());
        CHECK(result.value().isPartial);
        CHECK(result.value().report.hasLoss());
    }
    CHECK_FALSE(readRtf(whole).isPartial);
    CHECK(shown(readRtf(whole + "} garbage {").document) == shown(readRtf(whole).document));
}

TEST_CASE("rtf limits: numbers out of range") {
    const Document document =
        readRtf(
            rtf(R"(\fs99999999999\li-99999999\sl2147483647\cf-5\f-3\s-1\up99999999\charscalex0\ls-4\ilvl99\outlinelevel50\u99999999 ?x\par)"
                R"(\trowd\trleft99999999\cellx-5\cellx99999999999\cellx3\intbl a\cell b\cell c\cell\row)"))
            .document;
    CHECK(lookAt(document, 0, 1).size == fromPoints(1638));
    CHECK(lookOf(document, 0).indentStart == fromTwips(-31680));
    CHECK(tableAt(document, 1)->grid.size() == 3);
}

TEST_CASE("rtf limits: groups, columns, blocks, looks and the file") {
    Limits limits;
    CHECK(tryRtf("{\\rtf1 " + repeated("{", 255) + "x" + repeated("}", 256)).ok());
    CHECK(refusal("{\\rtf1 " + repeated("{", 256) + "x" + repeated("}", 257)).starts_with("groups"));
    CHECK(refusal("{\\rtf1 {\\*\\none " + repeated("{", 1'000'000)).starts_with("groups"));
    CHECK(refusal(rtf(R"(\trowd)" + repeated("\\cellx100", 1025))).starts_with("columns"));
    limits.document.blocks = 10;
    CHECK(tryRtf(rtf(repeated("\\par", 10)), limits).ok());
    CHECK(refusal(rtf(repeated("\\par", 11)), limits).starts_with("paragraphs"));
    limits = {};
    limits.document.inlines = 10;
    CHECK(refusal(rtf(repeated("a{\\b b}", 6)), limits).starts_with("pieces"));
    limits = {};
    limits.keptBytes = 100'000;
    CHECK(refusal(rtf("x", "{\\stylesheet" + repeated("{\\s1 a;}", 5000) + "}"), limits)
              .starts_with("formatting"));
    CHECK(refusal(rtf("x", "{\\*\\listtable" + repeated("{\\list}", 5000) + "}"), limits)
              .starts_with("formatting"));
    std::string looks;
    for (int i = 0; i < 5000; ++i)
        looks += "\\expndtw" + std::to_string(i) + " x";
    CHECK(refusal(rtf(looks), limits).starts_with("formatting"));
    limits = {};
    limits.rtfFile = 20;
    CHECK(refusal(rtf("a long text"), limits).starts_with("the file"));
}

TEST_CASE("rtf limits: the bytes behind \\bin") {
    CHECK(shown(readRtf(rtf(R"({\*\x\bin3 {{{}a\bin2 }}b\bin-5 c)")).document) == "abc\n");
    const auto beyond = tryRtf("{\\rtf1 a{\\pict\\pngblip\\bin2000000000 abc}}");
    REQUIRE(beyond.ok());
    CHECK(shown(beyond.value().document) == "a\n");
    CHECK(beyond.value().isPartial);
}

TEST_CASE("rtf limits: circles and long chains of styles") {
    CHECK(
        shown(
            readRtf(
                rtf(R"(\s1 x\par\s3 y)",
                    R"({\stylesheet{\s1\sbasedon2 a;}{\s2\sbasedon1 b;}{\s3\sbasedon3 c;}{\s4\sbasedon99 d;}})"))
                .document) == "x\ny\n");
    std::string chain = "{\\stylesheet";
    for (int i = 200; i > 1; --i)
        chain += "{\\s" + std::to_string(i) + "\\sbasedon" + std::to_string(i - 1) + " n" +
                 std::to_string(i) + ";}";
    readRtf(rtf("\\s200 x", chain + "}"));
}

// None of them may take a time by the square of its length.
TEST_CASE("rtf limits: large input takes no long time") {
    const auto start = std::chrono::steady_clock::now();
    const std::size_t many = 50'000;
    static_cast<void>(tryRtf(rtf(repeated("{\\b x}y", many))));
    static_cast<void>(
        tryRtf(rtf(repeated("{\\field{\\*\\fldinst HYPERLINK \"a\"}{\\fldrslt b}}", many / 4))));
    static_cast<void>(tryRtf(rtf(repeated("\\trowd\\cellx900\\intbl a\\cell\\row", many / 4))));
    static_cast<void>(tryRtf(rtf(repeated("\\intbl a\\cell", many))));
    static_cast<void>(tryRtf(rtf(repeated("\\tx1\\tx2\\tx3", many))));
    static_cast<void>(tryRtf(rtf(repeated("{\\*\\pn\\pnlvlbody\\pndec}a\\par\\pard b\\par", many / 10))));
    static_cast<void>(tryRtf(rtf("x", "{\\stylesheet" + repeated("{\\s1 a;}", many) + "}")));
    static_cast<void>(tryRtf(rtf("x", "{\\fonttbl" + repeated("{\\f7 a;}", many) + "}")));
    static_cast<void>(tryRtf("{\\rtf1 " + repeated("{\\u233", many)));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(60));
}

TEST_CASE("rtf limits: tables of lists inside of one another") {
    for (const char* file :
         {R"({\rtf1{\*\listtable{\list{\listlevel{\list}}}}a})",
          R"({\rtf1{\*\listtable{\list{\listlevel{\leveltext{\list}x}}}}a})",
          R"({\rtf1{\*\listoverridetable{\listoverride{\lfolevel{\listlevel{\listoverride}}}}}a})",
          R"({\rtf1{\*\listtable{\list{\listlevel{\*\listoverridetable}}}}a})"})
        CHECK(shown(readRtf(file).document) == "a\n");
}

TEST_CASE("rtf limits: tables wider than any page do not change with each save") {
    std::string row = R"({\rtf1\trowd\trleft-100)";
    for (const char* edge : {"1000", "31000", "126000", "126710", "126720", "126720", "999999"})
        row += std::string(R"(\cellx)") + edge;
    const std::string once =
        writtenBy(RtfExporter(),
                  readRtf(row + R"(\intbl a\cell\cell\cell\cell\cell\cell\cell\row})").document)
            .file;
    CHECK(once.find("\\cellx126000\n") != std::string::npos);
    CHECK(writtenBy(RtfExporter(), readRtf(once).document).file == once);
    const std::string more = // the last cell has no edge of its own
        writtenBy(RtfExporter(), readRtf(R"({\rtf1\trowd\cellx999999\intbl a\cell b\cell\row})").document)
            .file;
    CHECK(writtenBy(RtfExporter(), readRtf(more).document).file == more);
    Table table = test::table(test::row(test::cell(p(u"a")), test::cell(p(u"b"))));
    table.grid = {fromPoints(1e6), fromPoints(3e6)};
    const ImportResult read = readRtf(writtenBy(RtfExporter(), doc(table, p(u""))).file);
    CHECK(tableAt(read.document, 0)->grid == std::vector<Emu>{fromTwips(23760), fromTwips(71280)});
}

TEST_CASE("rtf limits: columns behind the farthest edge stay when another row ends at it") {
    const std::string once =
        writtenBy(RtfExporter(), readRtf(R"({\rtf1\trowd\cellx126720\clmrg\cellx126720\cellx126720)"
                                         R"(\intbl a\cell\cell b\cell\row)"
                                         R"(\trowd\cellx126720\intbl c\cell\row})")
                                     .document)
            .file;
    CHECK(once.find("\\cellx126750\n") != std::string::npos);
    const ImportResult again = readRtf(once);
    CHECK(tableAt(again.document, 0)->grid.size() == 3);
    CHECK(again.report.items.empty());
    CHECK(writtenBy(RtfExporter(), again.document).file == once);
}

TEST_CASE("rtf limits: a font without a name counts as not said") {
    for (const char* words : {R"(\f1\rtlch\af8\ltrch)", R"(\f1\hich\af8\loch)", R"(\f1\dbch\af8\loch)",
                              R"(\rtlch\f1\ltrch\af8\rtlch)"}) {
        CAPTURE(words);
        const Document read =
            readRtf(rtf(R"(\ls1 a)",
                        std::string(R"({\fonttbl{\f8 ;}}{\*\listtable{\list{\listlevel\levelnfc0)"
                                    R"({\leveltext\'02\'00.;})") +
                            words + R"(}\listid7}}{\*\listoverridetable{\listoverride\listid7\ls1}})"))
                .document;
        const RunProps& look = *read.numbering->abstracts.at(0).levels.at(0).run;
        for (const auto* font : {&look.fontAscii, &look.fontHighAnsi, &look.fontEastAsia, &look.fontComplex})
            CHECK(*font == u"Georgia");
        const std::string once = writtenBy(RtfExporter(), read).file;
        CHECK(writtenBy(RtfExporter(), readRtf(once).document).file == once);
    }
}

TEST_CASE("rtf limits: styles inside of the fonts") {
    const std::string once =
        writtenBy(RtfExporter(), readRtf(R"({\rtf1{\fonttbl{\stylesheet{\s1 b;}}}a})").document).file;
    CHECK(writtenBy(RtfExporter(), readRtf(once).document).file == once);
}

TEST_CASE("rtf limits: long names are cut, and then stay the same") {
    const std::string name = std::string(254, 'a') + " bcd";
    const Document read =
        readRtf(rtf("\\s1 x\\par\\f7 y", "{\\stylesheet{\\s1 " + name + ";}}{\\fonttbl{\\f7 " + name + ";}}"))
            .document;
    CHECK(lookAt(read, 1, 0).fontAscii == std::u16string(254, u'a'));
    CHECK(read.styles->find(std::string(254, 'a')) != nullptr);
    const std::string once = writtenBy(RtfExporter(), read).file;
    CHECK(writtenBy(RtfExporter(), readRtf(once).document).file == once);
}

TEST_CASE("rtf limits: labels of lists with more than 127 characters") {
    const auto labelOf = [](const Document& document) {
        return document.numbering->abstracts.at(0).levels.at(0).text;
    };
    const auto saved = [&labelOf](const std::u16string& label) {
        NumberingLevel level;
        level.format = NumberFormat::Bullet;
        level.text = label;
        AbstractNumbering list;
        list.id = {1};
        list.levels = {level};
        Numbering numbering;
        numbering.abstracts = {list};
        numbering.instances = {{{1}, {1}, {}}};
        ParagraphProps listed;
        listed.numbering = NumId{1};
        listed.numberingLevel = 0U;
        Paragraph paragraph = p(u"x");
        paragraph.props = ref(listed);
        Document document = doc(paragraph);
        document.numbering = ref(numbering);
        return labelOf(readRtf(writtenBy(RtfExporter(), document).file).document);
    };
    for (const std::size_t length : {127U, 128U, 200U, 255U}) {
        CAPTURE(length);
        CHECK(saved(std::u16string(length, u'a')) == std::u16string(length, u'a'));
    }
    CHECK(saved(std::u16string(300, u'a')) == std::u16string(255, u'a'));
    CHECK(saved(std::u16string(254, u'a') + u"\U0001F600") == std::u16string(254, u'a')); // not half of it

    const std::string old(300, 'a');
    const Document read =
        readRtf(rtf("{\\*\\pn\\pnlvlbody\\pndec{\\pntxtb " + old + "}{\\pntxta " + old + "}}x\\par"))
            .document;
    CHECK(labelOf(read) == std::u16string(100, u'a') + u"%1" + std::u16string(100, u'a'));
    const std::string once = writtenBy(RtfExporter(), read).file;
    CHECK(writtenBy(RtfExporter(), readRtf(once).document).file == once);
}

TEST_CASE("rtf limits: a known style that is based on a later one leaves the styles in their order") {
    const std::string once =
        writtenBy(RtfExporter(),
                  readRtf(rtf("x", "{\\stylesheet{\\s0\\sbasedon9 Normal;}{\\s8 a;}{\\s9 b;}}")).document)
            .file;
    CHECK(once.find(" a;}") < once.find(" b;}"));
    CHECK(writtenBy(RtfExporter(), readRtf(once).document).file == once);
}
