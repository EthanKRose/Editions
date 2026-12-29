#include "core/style/default_document.h"
#include "support/build.h"
#include "support/docx.h"
#include "support/docx_out.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

std::string repeated(std::string_view piece, std::size_t count) {
    std::string result;
    for (std::size_t i = 0; i < count; ++i)
        result += piece;
    return result;
}

std::string nested(std::string_view open, std::string_view inside, std::string_view close,
                   std::size_t depth) {
    return repeated(open, depth) + std::string(inside) + repeated(close, depth);
}

std::string tables(std::size_t depth) {
    return nested("<w:tbl><w:tr><w:tc>", "<w:p/>", "</w:tc></w:tr></w:tbl><w:p/>", depth);
}
std::string controls(std::size_t depth) {
    return nested("<w:sdt><w:sdtContent>", "<w:p/>", "</w:sdtContent></w:sdt>", depth);
}

bool names(const std::string& error, std::string_view what, std::size_t most, const std::string& unit = "") {
    return error.find(what) != std::string::npos && error.ends_with("at most " + std::to_string(most) + unit);
}

std::string tableWith(std::string_view rowProps, std::string_view cellProps, std::size_t columns = 0) {
    return "<w:tbl><w:tblGrid>" + repeated("<w:gridCol/>", columns) + "</w:tblGrid><w:tr><w:trPr>" +
           std::string(rowProps) + "</w:trPr><w:tc><w:tcPr>" + std::string(cellProps) +
           "</w:tcPr><w:p/></w:tc></w:tr></w:tbl><w:p/>";
}

} // namespace

TEST_CASE("docx: tables and content controls nest as deep as the limit and no deeper") {
    CHECK(errorOf(docx(tables(32))).empty());
    CHECK(names(errorOf(docx(tables(33))), "nesting", 32));
    CHECK(errorOf(docx(controls(32))).empty());
    CHECK(names(errorOf(docx(controls(33))), "nesting", 32));
    Limits limits;
    limits.document.blockNesting = 2;
    CHECK(errorOf(docx("<w:sdt><w:sdtContent>" + tables(1) + "</w:sdtContent></w:sdt>"), limits).empty());
    CHECK(names(errorOf(docx("<w:sdt><w:sdtContent>" + tables(2) + "</w:sdtContent></w:sdt>"), limits),
                "nesting", 2));
}

TEST_CASE("docx: wrappers in a paragraph, around rows and around cells have the same limit") {
    const auto inParagraph = [](std::size_t depth) {
        return docx("<w:p>" + nested("<w:ins>", "<w:r/>", "</w:ins>", depth) + "</w:p>");
    };
    CHECK(errorOf(inParagraph(32)).empty());
    CHECK(names(errorOf(inParagraph(33)), "nesting", 32));
    const auto aroundRows = [](std::size_t depth) {
        return docx("<w:tbl>" +
                    nested("<w:customXml>", "<w:tr><w:tc><w:p/></w:tc></w:tr>", "</w:customXml>", depth) +
                    "</w:tbl><w:p/>");
    };
    CHECK(errorOf(aroundRows(32)).empty());
    CHECK(names(errorOf(aroundRows(33)), "nesting", 32));
    const auto aroundCells = [](std::size_t depth) {
        return docx("<w:tbl><w:tr>" +
                    nested("<w:customXml>", "<w:tc><w:p/></w:tc>", "</w:customXml>", depth) +
                    "</w:tr></w:tbl><w:p/>");
    };
    CHECK(errorOf(aroundCells(32)).empty());
    CHECK(names(errorOf(aroundCells(33)), "nesting", 32));
}

TEST_CASE("docx: the deepest file fits on the small stack of a thread") {
    // Each level with all that can be around a cell, up to the depth that XML may have.
    const std::string open = "<w:tbl><w:customXml><w:tr><w:customXml><w:tc><w:customXml>";
    const std::string close = "<w:p/></w:customXml></w:tc></w:customXml></w:tr></w:customXml></w:tbl><w:p/>";
    const std::string inside =
        "<w:p>" + nested("<w:ins>", "<w:r><w:t>x</w:t></w:r>", "</w:ins>", 32) + "</w:p>";
    const std::string file = docx(nested(open, inside, close, 16));
    std::string error = "not read";
    std::thread([&] { error = errorOf(file); }).join(); // 512 KB on macOS
    CHECK(error.empty());
}

TEST_CASE("docx: deep XML in unknown content is no deep block") {
    CHECK(errorOf(docx(nested("<x:a>", "", "</x:a>", 200) + "<w:p/>")).empty());
    CHECK_FALSE(errorOf(docx(nested("<x:a>", "", "</x:a>", 300) + "<w:p/>")).empty());
}

TEST_CASE("docx: a table has as many columns as the limit and no more, whoever asks for them") {
    CHECK(errorOf(docx(tableWith("", "", 1024))).empty());
    CHECK(names(errorOf(docx(tableWith("", "", 1025))), "columns of a table", 1024));
    CHECK(errorOf(docx(tableWith("", "<w:gridSpan w:val=\"1024\"/>"))).empty());
    CHECK(names(errorOf(docx(tableWith("", "<w:gridSpan w:val=\"1025\"/>"))), "columns of a table", 1024));
    CHECK(names(errorOf(docx(tableWith("<w:gridBefore w:val=\"1000\"/><w:gridAfter w:val=\"24\"/>", ""))),
                "columns of a table", 1024));
    CHECK(names(errorOf(docx(tableWith("<w:gridAfter w:val=\"99999999999999999999\"/>",
                                       "<w:gridSpan w:val=\"4294967295\"/>"))),
                "columns of a table", 1024));
    const std::string merged = "<w:tc><w:tcPr><w:gridSpan w:val=\"600\"/><w:hMerge/></w:tcPr><w:p/></w:tc>";
    CHECK(names(
        errorOf(docx("<w:tbl><w:tr><w:tc><w:tcPr><w:gridSpan w:val=\"600\"/><w:hMerge w:val=\"restart\"/>"
                     "</w:tcPr><w:p/></w:tc>" +
                     merged + "</w:tr></w:tbl><w:p/>")),
        "columns of a table", 1024));
}

TEST_CASE("docx: a document has as many blocks as the limit and no more, whatever they are") {
    // 8: the table, its row, its cell and the paragraph there, a wrapper and its paragraph, x:a, the last.
    const std::string file =
        docx("<w:tbl><w:tr><w:tc><w:p/></w:tc></w:tr></w:tbl>" + controls(1) + "<x:a/><w:p/>");
    Limits limits;
    limits.document.blocks = 8;
    CHECK(errorOf(file, limits).empty());
    limits.document.blocks = 7;
    CHECK(names(errorOf(file, limits), "blocks", 7));
    // Those of other stories count too, and those that a repair adds.
    const std::string header =
        docx("<w:sectPr><w:headerReference r:id=\"h1\"/></w:sectPr>", {headerPart("h1", "")});
    limits.document.blocks = 2;
    CHECK(errorOf(header, limits).empty());
    limits.document.blocks = 1;
    CHECK(names(errorOf(header, limits), "blocks", 1));
}

TEST_CASE("docx: a document has as many runs, objects and changes as the limit and no more") {
    // 7: a break and its run, a tab as its own run with the mark of its change, the mark of the paragraph,
    // and the same break in the header.
    const std::string bold = "<w:rPr><w:b/></w:rPr>";
    const std::string breaks = "<w:p><w:r><w:br w:type=\"page\"/></w:r></w:p>";
    const std::string file =
        docx("<w:p><w:pPr><w:rPr><w:ins w:author=\"A\"/></w:rPr></w:pPr><w:r><w:br w:type=\"page\"/></w:r>"
             "<w:ins w:author=\"A\"><w:r>" +
                 bold +
                 "<w:tab/></w:r></w:ins></w:p>"
                 "<w:sectPr><w:headerReference r:id=\"h1\"/></w:sectPr>",
             {headerPart("h1", breaks)});
    Limits limits;
    limits.document.inlines = 7;
    CHECK(errorOf(file, limits).empty());
    limits.document.inlines = 6;
    CHECK(names(errorOf(file, limits), "runs, objects and changes", 6));
}

TEST_CASE("docx: authors of changes count as kept content") {
    std::string changes;
    for (int i = 0; i < 400; ++i)
        changes += "<w:ins w:author=\"" + std::string(1000, 'a') + std::to_string(i) +
                   "\"><w:r><w:t>a</w:t></w:r></w:ins>";
    Limits limits;
    limits.keptBytes = 1'000'000;
    CHECK(names(errorOf(docx("<w:p>" + changes + "</w:p>"), limits), "kept content", 1'000'000, " bytes"));
}

TEST_CASE("docx: small tables that ask for many columns cannot take all memory") {
    Limits limits;
    limits.xmlNodes = 5000;
    CHECK(errorOf(docx(repeated(tableWith("", "<w:gridSpan w:val=\"1000\"/>"), 5)), limits).empty());
    CHECK(names(errorOf(docx(repeated(tableWith("", "<w:gridSpan w:val=\"1000\"/>"), 6)), limits),
                "columns of all tables", 5000));
}

// How many of these a file may keep: one long string and very many short uses of it.
TEST_CASE("docx: a long string that is used very often cannot take all memory") {
    constexpr std::size_t count = 300;
    const std::string longText(10'000, 'u');
    Limits limits;
    limits.keptBytes = 1'000'000; // 100 of them
    const auto isRefused = [&](const std::string& file) {
        return names(errorOf(file, limits), "kept content", limits.keptBytes, " bytes") &&
               errorOf(file).empty();
    };
    const auto withLongName = [&](std::string_view inside) {
        std::string main = rootOf("document", "<w:body>" + std::string(inside) + "</w:body>");
        main.insert(main.find(" xmlns:w="), " xmlns:y=\"" + longText + "\"");
        return zipOf(entriesOf(main, {}));
    };
    CHECK(isRefused(withLongName(repeated("<y:a/>", count) + "<w:p/>")));
    std::string attributes;
    for (std::size_t i = 0; i < count; ++i)
        attributes.append(" y:a").append(std::to_string(i)).append("=\"\"");
    CHECK(isRefused(withLongName("<w:p><w:pPr><w:ind" + attributes + "/></w:pPr></w:p>")));
    CHECK(
        isRefused(docx(repeated("<x:a r:id=\"q\"/>", count) + "<w:p/>", {},
                       {relationshipTo("q", "t", "http://e.org/" + longText) + " TargetMode=\"External\""})));

    const DocxPart theme{"theme", "theme", "word/theme/theme1.xml",
                         "application/vnd.openxmlformats-officedocument.theme+xml",
                         "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\">"
                         "<a:themeElements><a:fontScheme><a:minorFont><a:latin typeface=\"" +
                             longText + "\"/></a:minorFont></a:fontScheme></a:themeElements></a:theme>"};
    std::string runs;
    for (std::size_t i = 0; i < count; ++i)
        runs.append("<w:r><w:rPr><w:rFonts w:asciiTheme=\"minorHAnsi\"/><w:sz w:val=\"")
            .append(std::to_string(i + 2))
            .append("\"/></w:rPr><w:t>a</w:t></w:r>");
    CHECK(isRefused(docx("<w:p>" + runs + "</w:p>", {theme})));
}

TEST_CASE("docx: kept content may be as large as the limit and no larger") {
    // <x:a/> with its prefix and the name urn:x, and x:a in the report, in UTF-16.
    constexpr std::size_t bytes = sizeof(OpaqueXml) + 6 + sizeof(NamespaceBinding) + 1 + 5 + 6;
    Limits limits;
    limits.keptBytes = bytes;
    CHECK(errorOf(docx("<x:a/><w:p/>"), limits).empty());
    limits.keptBytes = bytes - 1;
    CHECK(names(errorOf(docx("<x:a/><w:p/>"), limits), "kept content", bytes - 1, " bytes"));
}

TEST_CASE("docx: limits of the package hold for the parts that are read late") {
    Limits limits;
    limits.xmlNodes = 200;
    const std::string many = repeated("<w:p/>", 300);
    CHECK_FALSE(
        errorOf(docx("<w:p/><w:sectPr><w:headerReference r:id=\"h1\"/></w:sectPr>", {headerPart("h1", many)}),
                limits)
            .empty());
}

TEST_CASE("docx: nothing takes time by the square of its number") {
    constexpr std::size_t count = 20'000;
    std::string ranges, wrappers;
    for (std::size_t i = 0; i < count; ++i) {
        ranges += "<w:permStart w:id=\"" + std::to_string(i) + "\"/>";
        wrappers += "<w:smartTag><w:r><w:t>a</w:t></w:r></w:smartTag>";
    }
    for (std::size_t i = 0; i < count; ++i)
        ranges += "<w:permEnd w:id=\"" + std::to_string(i) + "\"/>";
    std::string definitions, lists, references;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string id = std::to_string(i + 1);
        definitions.append("<w:abstractNum w:abstractNumId=\"").append(id).append("\"/>");
        lists.append("<w:num w:numId=\"").append(id).append("\"><w:abstractNumId w:val=\"").append(id);
        lists.append("\"/></w:num>");
        references.append("<w:p><w:pPr><w:numPr><w:numId w:val=\"").append(id);
        references.append("\"/></w:numPr></w:pPr></w:p>");
    }
    const std::string tabs =
        "<w:p><w:pPr><w:tabs>" + repeated("<w:tab w:pos=\"1\"/>", count) + "</w:tabs></w:pPr></w:p>";
    const std::string row = "<w:tr><w:tc><w:tcPr><w:vMerge/></w:tcPr><w:p/></w:tc></w:tr>";
    const std::string table = "<w:tbl>" + repeated(row, count / 10) + "</w:tbl>";
    const auto start = std::chrono::steady_clock::now();
    read(docx("<w:p>" + ranges + wrappers + "</w:p>" + references + tabs + table + "<w:p/>",
              {numbering(definitions + lists)}));
    // Under a second in Debug. By the square, each of them takes minutes.
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(60));
}

TEST_CASE("docx writer: what could not be opened again is refused, and names the limit") {
    const std::string text = "<w:p><w:r><w:t>" + std::string(3000, 'a') + "</w:t></w:r></w:p>";
    const Document document =
        read(docx(repeated(text, 20) + "<w:sectPr><w:headerReference r:id=\"h1\"/></w:sectPr>",
                  {headerPart("h1", "<w:p/>")}))
            .document;
    const auto errorWith = [&](const Limits& limits) {
        MemorySink sink;
        const auto result = DocxExporter(limits).write(document, {}, sink, {});
        return result.ok() ? "" : result.error().message;
    };
    CHECK(errorWith({}) == "");
    Limits limits;
    SECTION("the nodes of a part") {
        limits.xmlNodes = 100;
        CHECK(errorWith(limits) == "XML nodes of a part: at most 100");
    }
    SECTION("the size of a part") {
        limits.xmlPart = 50'000;
        CHECK(errorWith(limits).starts_with("an XML part: at most "));
    }
    SECTION("the size of all parts") {
        limits.unpacked = 61'000;
        CHECK(errorWith(limits).starts_with("all parts of the file unpacked: at most "));
    }
    SECTION("the number of parts") {
        limits.zipEntries = 4;
        CHECK(errorWith(limits) == "parts of the file: at most 4");
    }
    SECTION("the relationships") {
        limits.relationships = 1;
        CHECK(errorWith(limits) == "relationships of the file: at most 1");
    }
    // And each of them is one that the reader has: what it takes is written.
    limits = {};
    limits.xmlNodes = 200;
    limits.zipEntries = 10;
    const std::string file = write(document).file;
    MemorySource source(bytesOf(file));
    REQUIRE(OpcPackage::read(source, limits).ok());
    CHECK(errorWith(limits) == "");
}

TEST_CASE("docx writer: nothing takes time by the square of its number") {
    // Pictures that no part has yet, and links beside controls.
    constexpr std::uint32_t count = 20'000;
    constexpr std::uint32_t most = 9'900; // a file can have 10,000 parts
    Paragraph pictures = p(std::u16string(most, objectCharacter));
    for (std::uint32_t i = 0; i < most; ++i) {
        Image image;
        std::vector<std::byte> bytes(4);
        for (std::size_t byte = 0; byte < 4; ++byte)
            bytes[byte] = static_cast<std::byte>(i >> (8 * byte));
        image.blob = Blob(std::move(bytes));
        pictures.objects.emplace_back(ref(std::move(image)));
    }
    std::string line;
    for (std::uint32_t i = 0; i < count; ++i)
        line += "<w:hyperlink w:anchor=\"a" + std::to_string(i) +
                "\"><w:r><w:t>a</w:t></w:r></w:hyperlink><w:smartTag><w:r><w:t>b</w:t></w:r></w:smartTag>";
    const Document links = read(docx("<w:p>" + line + "</w:p>")).document;
    pictures.id = {1};
    const Document images = withBody(defaultDocument(PageSize::Letter), blocks(std::move(pictures)));
    const auto start = std::chrono::steady_clock::now();
    write(images);
    write(links);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(60));
}
