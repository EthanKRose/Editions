#include "io/markdown/markdown_exporter.h"
#include "io/markdown/markdown_importer.h"
#include "support/docx.h"
#include "support/text_files.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <utility>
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
    for (const char* file : {"---\n\nText.\n", "Text.\n\n---\n\na: b\n\n---\n",
                             "---\n\nIntro text\n\n# Title\n\n---\n\nmore\n", "---\n\na: b\n\n...\n"}) {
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
    CHECK(saved("[a]\n\n[a]:\nu\n") == "[a](u)\n"); // with its address in the next line
    // The first of two counts.
    CHECK(saved("[a]\n\n[a]: u\n[A]: v\n") == "[a](u)\n\n[A]: v\n");
    // Used by a picture, which has an address with an escape.
    CHECK(saved("![a]\n\n[a]: u\\_v\n[b]: w\n").starts_with("![a](u_v)\n"));
}

TEST_CASE("markdown file: what only looks like a definition is text") {
    for (const char* file :
         {"```\n[a]: b\n```\n", "\\[a\\]: b\n", "a [a]: b\n", "```\n- [a]: http://b.example\n```\n",
          "```\n> [a]: b\n```\n", "```\n1. [a]: /b 'title'\n  [c]: d,\n```\n"}) {
        CAPTURE(file);
        CHECK(saved(file) == file);
        CHECK(told(file, LossSeverity::Preserved).empty());
    }
    CHECK(saved("    - [a]: b\n") == "```\n- [a]: b\n```\n");
    CHECK(saved("Text\n[a]: b\n") == "Text [a]: b\n");
    CHECK(saved("<div>\n[a]: b\n</div>\n") == "\\<div>\\\n\\[a\\]: b\\\n\\</div>\n");
}

TEST_CASE("markdown file: what goes at a save is told as lost") {
    CHECK(told("| a |\n|---|\n| 1 | 2 |\n", LossSeverity::Lost) ==
          Told{"cells beyond the columns of a table"});
    CHECK(told("| a | b |\n|---|---|\n| 1 | |\n| 1 | 2 | |\n| `c\\|d` |\n", LossSeverity::Lost).empty());
    CHECK(told("[![](p)](u)\n", LossSeverity::Lost).empty());
    CHECK(told("a [](u) b\n", LossSeverity::Lost) == Told{"links without text"});
    CHECK(told("[a]() [b](<>)\n", LossSeverity::Lost) == Told{"links without an address"});
}

TEST_CASE("markdown file: many definitions take no long time") {
    const std::string file = repeated("[a]: b\n", 300'000);
    const ImportResult content = readBy(MarkdownImporter(), file);
    CHECK_FALSE(content.report.items.empty());
    readBy(MarkdownImporter(), "[a]: b\n" + repeated("[a] ", 200'000));
    readBy(MarkdownImporter(), "---\n" + repeated("a: b\n", 1'000'000));
}

TEST_CASE("markdown file: brackets are escaped only if a definition could make a link of them") {
    CHECK(saved("\\[b\\] \\[B\\] [^1] [[b x]]\n\n[b]: u\n") == "\\[b\\] \\[B\\] [^1] [[b x]]\n\n[b]: u\n");
    CHECK(saved("- \\[x\\] a\n- [ ] b\n\n[x]: u\n") == "- \\[x\\] a\n- [ ] b\n\n[x]: u\n");
}

TEST_CASE("markdown file: a definition fits a label with other spaces, or letters that mean the same") {
    // A no-break space, the sign for Kelvin, the long s, the sharp s small and large, and ligatures.
    for (const auto& [label, text] : std::vector<std::pair<std::string, std::string>>{{"\u00A0\u3000d", "d"},
                                                                                      {"a\u00A0b", "a b"},
                                                                                      {"\u212A", "k"},
                                                                                      {"\u017F", "S"},
                                                                                      {"\u00DF", "ss"},
                                                                                      {"\u1E9E", "SS"},
                                                                                      {"\uFB00", "ff"},
                                                                                      {"\uFB01", "fi"},
                                                                                      {"\uFB02", "fl"},
                                                                                      {"\uFB03", "ffi"},
                                                                                      {"\uFB04", "ffl"},
                                                                                      {"\uFB05", "st"},
                                                                                      {"\uFB06", "st"}}) {
        CAPTURE(text);
        std::string file = "\\[";
        file.append(text).append("\\]x\n\n[").append(label).append("]: u\n");
        CHECK(saved(file) == file);
    }
    CHECK(saved("[e]x\n\n[\u00E9]: u\n") == "[e]x\n\n[\u00E9]: u\n");
}

TEST_CASE("markdown file: markup of other programs stays, or is told") {
    for (const char* file :
         {"Text.[^1] And[^note]\n\n[^1]: My reference text.\n", "> [!NOTE]\n", "[[Wiki Page]]\n",
          "$a_b$ and $\\alpha_{i}$\n", "https://example.com/some_page_here/a_(b)\n",
          ":::note\n\nText.\n\n:::\n", "snake_case, C:\\dir and [0, 1]\n", "It costs $5 or $6.\n"}) {
        CAPTURE(file);
        CHECK(saved(file) == file);
        CHECK(told(file, LossSeverity::Approximated).empty());
    }
    const auto changed = [](std::string_view file) { return told(file, LossSeverity::Approximated); };
    CHECK(changed("> [!NOTE]\n> Useful.\n") == Told{"alerts"});
    CHECK(changed("[^1]: My text.\n[^2]: Other text here.\n") == Told{"footnotes"});
    CHECK(changed("a[^1]\n\n[^1]: https://x.example\n") == Told{"footnotes"}); // a link for our reader
    CHECK(changed(":::note\nx\n:::\n") == Told{"blocks between :::"});
    CHECK(changed("Text\n:::\n") == Told{"blocks between :::"});
    CHECK(changed("$$\nx\n$$\n") == Told{"formulas"});
    CHECK(changed("So $\\{a\\}$.\n") == Told{"formulas"});
    CHECK(changed("So $a*b$.\n") == Told{"formulas"});
    CHECK(changed("```\n:::a\nb\n$a*b$\n```\n").empty());
}

TEST_CASE("markdown file: two blocks of code in a row stay two") {
    for (const char* file : {"```js\na\n```\n\n```js\nb\n```\n",
                             "- x\n\n  ```\n  a\n  ```\n\n  ```\n  b\n  ```\n", "```\n```\n\n```\n```\n"}) {
        CAPTURE(file);
        CHECK(saved(file) == file);
    }
}
