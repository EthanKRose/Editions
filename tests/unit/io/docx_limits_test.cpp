#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <thread>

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

bool names(const std::string& error, std::string_view what, std::size_t most) {
    return error.find(what) != std::string::npos && error.ends_with("at most " + std::to_string(most));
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

TEST_CASE("docx: small tables that ask for many columns cannot take all memory") {
    Limits limits;
    limits.xmlNodes = 5000;
    CHECK(errorOf(docx(repeated(tableWith("", "<w:gridSpan w:val=\"1000\"/>"), 5)), limits).empty());
    CHECK(names(errorOf(docx(repeated(tableWith("", "<w:gridSpan w:val=\"1000\"/>"), 6)), limits),
                "columns of all tables", 5000));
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
