#include "io/markdown/markdown_exporter.h"
#include "io/markdown/markdown_importer.h"
#include "support/docx.h"
#include "support/text_files.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;

// What a Markdown file has and the document does not show.

namespace {

using Told = std::vector<std::string>;

// Read and written again, and checked.
std::string saved(std::string_view file) {
    const ImportResult content = readBy(MarkdownImporter(), file);
    ExportContext context;
    context.form = content.form;
    const std::string result = writtenBy(MarkdownExporter(), content.document, context).file;
    MemorySource source(bytesOf(result));
    const auto check = verifyMarkdown(content.document, context, source, {});
    CHECK((check.ok() ? "" : check.error().message) == "");
    return result;
}
Told told(std::string_view file, LossSeverity severity) {
    Told result;
    for (const LossItem& each : readBy(MarkdownImporter(), file).report.items)
        if (each.severity == severity)
            result.push_back(toUtf8(each.detail));
    return result;
}
std::string repeated(std::string_view piece, std::size_t times) {
    std::string result;
    for (; times > 0; --times)
        result += piece;
    return result;
}

} // namespace

TEST_CASE("markdown file: front matter is kept as it is") {
    for (const char* file :
         {"---\ntitle: \"a *b*\"\ntags: [x, y]\n---\n\n# Title\n\nText.\n", "---\ntitle: a\n...\nText.\n",
          "---\n---\n", "---\na: b\n---\n", "---\r\na: |\r\n\r\n  c\r\n---\r\n\r\n\r\nText.\r\n",
          "---\na: b\n---\n---\n", "\xEF\xBB\xBF---\na: \xC3\xA9\n---\nText.\n"}) {
        CAPTURE(file);
        CHECK(saved(file) == file);
        CHECK(told(file, LossSeverity::Preserved) == Told{"front matter"});
        CHECK(told(file, LossSeverity::Lost).empty());
    }
    CHECK(writtenBy(MarkdownExporter(), readBy(MarkdownImporter(), "---\na: b\n---\n\nText.\n").document)
              .file == "Text.\n"); // so nothing of it is in the document
    CHECK(saved("---\na: b\n---") == "---\na: b\n---\n");
}

TEST_CASE("markdown file: lines that are no front matter") {
    for (const char* file : {"---\n\nText.\n", "Text.\n\n---\n\na: b\n\n---\n", "***\n\na: b\n\n---\n"}) {
        CAPTURE(file);
        CHECK(saved(file) == file);
        CHECK(told(file, LossSeverity::Preserved).empty());
    }
}

TEST_CASE("markdown file: definitions of links that nothing uses are kept") {
    CHECK(saved("[a] and [b][c]\n\n[a]: u\n[c]: v 'title'\n[b]: w\n[//]: # (a note)\n") ==
          "[a](u) and [b](v \"title\")\n\n[b]: w\n[//]: # (a note)\n");
    CHECK(saved("[b]: w\n\n> [c]:\n> <x y>\n> 'title'\n\nText.\n") ==
          "Text.\n\n[b]: w\n[c]:\n<x y>\n'title'\n");
    CHECK(saved("[b]: w\n") == "[b]: w\n");
    CHECK(saved("- a\n\n  [b]: w\n") == "- a\n\n[b]: w\n");
    CHECK(told("[b]: w\n[c]: x\n", LossSeverity::Preserved) == Told{"link definitions that nothing uses"});
    CHECK(saved("[a\nb]: c\n") == "[a\nb]: c\n");
    // The first of two counts.
    CHECK(saved("[a]\n\n[a]: u\n[A]: v\n") == "[a](u)\n\n[A]: v\n");
    // Used by a picture, which has an address with an escape.
    CHECK(saved("![a]\n\n[a]: u\\_v\n[b]: w\n").starts_with("![a](u_v)\n"));
}

TEST_CASE("markdown file: what only looks like a definition is text") {
    for (const char* file : {"```\n[a]: b\n```\n", "\\[a\\]: b\n", "a \\[a\\]: b\n"}) {
        CAPTURE(file);
        CHECK(saved(file) == file);
        CHECK(told(file, LossSeverity::Preserved).empty());
    }
    CHECK(saved("Text\n[a]: b\n") == "Text \\[a\\]: b\n");
    CHECK(saved("<div>\n[a]: b\n</div>\n") == "\\<div>\\\n\\[a\\]: b\\\n\\</div>\n");
}

TEST_CASE("markdown file: what goes at a save is told as lost") {
    CHECK(told("| a |\n|---|\n| 1 | 2 |\n", LossSeverity::Lost) ==
          Told{"cells beyond the columns of a table"});
    CHECK(told("| a | b |\n|---|---|\n| 1 | |\n| 1 | 2 | |\n| `c\\|d` |\n", LossSeverity::Lost).empty());
    CHECK(told("[![](p)](u)\n", LossSeverity::Lost).empty());
    CHECK(told("a [](u) b\n", LossSeverity::Lost) == Told{"links without text"});
}

TEST_CASE("markdown file: many definitions take no long time") {
    const std::string file = repeated("[a]: b\n", 300'000);
    const ImportResult content = readBy(MarkdownImporter(), file);
    CHECK_FALSE(content.report.items.empty());
    readBy(MarkdownImporter(), "[a]: b\n" + repeated("[a] ", 200'000));
    readBy(MarkdownImporter(), "---\n" + repeated("a: b\n", 1'000'000));
}
