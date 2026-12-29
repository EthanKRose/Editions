#include "core/derived/list_labels.h"
#include "io/markdown/markdown_importer.h"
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

ImportResult read(std::string_view file) { return readBy(MarkdownImporter(), file); }
std::string refusal(std::string_view file, const Limits& limits = {}) {
    return refusalBy(MarkdownImporter(), file, limits);
}

std::string inlineOf(const Paragraph& paragraph) {
    std::string result;
    std::uint32_t start = 0;
    std::size_t object = 0;
    for (const Run& run : paragraph.runs) {
        std::string marks;
        marks += run.props->bold.value_or(false) ? "b" : "";
        marks += run.props->italic.value_or(false) ? "i" : "";
        marks += run.props->strike.value_or(false) ? "s" : "";
        marks += run.props->style == "HTMLCode" ? "c" : "";
        marks += run.props->style == "LinkedPicture" ? "p" : "";
        std::string text;
        for (const char16_t unit : paragraph.text.substr(start, run.end - start)) {
            if (unit == objectCharacter)
                text.append("{")
                    .append(toUtf8(std::get<Ref<Image>>(paragraph.objects[object++])->altText))
                    .append("}");
            else
                text += unit == u'\n' ? "/" : toUtf8(std::u16string(1, unit));
        }
        start = run.end;
        if (run.link)
            marks += "@" + toUtf8(run.link->url + (run.link->anchor.empty() ? u"" : u"#") + run.link->anchor +
                                  (run.link->tooltip.empty() ? u"" : u"'") + run.link->tooltip);
        if (marks.empty())
            result += text;
        else
            result.append("<").append(marks).append(":").append(text).append(">");
    }
    return result;
}

// A line for each block: its style, its list and level, its indent in half inches, and its content.
std::vector<std::string> linesOf(const BlockList& blocks) {
    std::vector<std::string> result;
    for (const Block& each : blocks) {
        if (const auto* table = std::get_if<Ref<Table>>(&each)) {
            for (const Ref<Row>& row : (*table)->rows) {
                std::string line = "|";
                for (const Ref<Cell>& cell : row->cells) {
                    const Paragraph& content = *std::get<Ref<Paragraph>>(cell->children.front());
                    const Alignment alignment = content.props->alignment.value_or(Alignment::Start);
                    line += (alignment == Alignment::Center ? "^"
                             : alignment == Alignment::End  ? ">"
                                                            : "") +
                            inlineOf(content) + "|";
                }
                result.push_back(line);
            }
            continue;
        }
        const Paragraph& paragraph = *std::get<Ref<Paragraph>>(each);
        const ParagraphProps& props = *paragraph.props;
        std::string line = props.style.value_or("");
        if (props.numbering)
            line += " " + std::to_string(props.numbering->value) + "." +
                    std::to_string(props.numberingLevel.value_or(0));
        if (props.indentStart)
            line += " +" + std::to_string(*props.indentStart / fromPoints(36));
        if (props.borderBottom)
            line += " line";
        result.push_back(line + ": " + inlineOf(paragraph));
    }
    return result;
}
using Lines = std::vector<std::string>;
Lines linesOf(std::string_view file) { return linesOf(body(read(file).document)); }
Lines told(std::string_view file) { return detailsOf(read(file).report); }

std::string repeated(std::string_view piece, std::size_t times) {
    std::string result;
    for (std::size_t i = 0; i < times; ++i)
        result += piece;
    return result;
}

} // namespace

TEST_CASE("markdown reader: paragraphs, headings and lines") {
    CHECK(linesOf("one\ntwo\n\nthree  \nfour\\\nfive\n") == Lines{": one two", ": three/four/five"});
    CHECK(linesOf("# a\n\n###### b #\n\nc\n===\n\n***\n") ==
          Lines{"Heading1: a", "Heading6: b", "Heading1: c", " line: "});
    CHECK(linesOf("") == Lines{": "});
}

TEST_CASE("markdown reader: formatting of text") {
    CHECK(linesOf("a **b _c_** ~~d~~ `e  *f*` g*h*i") == Lines{": a <b:b ><bi:c> <s:d> <c:e  *f*> g<i:h>i"});
    CHECK(linesOf("&copy; &#x41;&#10;\\* &nosuch; &NotEqualTilde;") ==
          Lines{": \u00A9 A/* &nosuch; \u2242\u0338"});
    CHECK(linesOf("&#0;&#xFFFC;&#xD800;&#8;") == Lines{": \uFFFD\uFFFD\uFFFD\uFFFD"});
}

TEST_CASE("markdown reader: links keep their address") {
    CHECK(linesOf("[a **b**](https://x.example/?a=1&amp;b \"tip\") [c](#place) <https://y.example>") ==
          Lines{": <@https://x.example/?a=1&b'tip:a ><b@https://x.example/?a=1&b'tip:b> <@#place:c> "
                "<@https://y.example:https://y.example>"});
    CHECK(linesOf("[a][x]\n\n[x]: file:///etc/passwd") == Lines{": <@file:///etc/passwd:a>"});
}

TEST_CASE("markdown reader: lists") {
    CHECK(linesOf("- a\n- b\n  - c\n\n  more\n\n      code\n- d\n") ==
          Lines{"ListParagraph 1.0: a", "ListParagraph 1.0: b", "ListParagraph 1.1: c",
                "ListParagraph +1: more", "HTMLPreformatted +1: code", "ListParagraph 1.0: d"});
    const Document document = read("3. a\n   1. b\n4. c\n\n1) d\n").document;
    CHECK(linesOf(body(document)) == Lines{"ListParagraph 1.0: a", "ListParagraph 2.1: b",
                                           "ListParagraph 1.0: c", "ListParagraph 3.0: d"});
    std::vector<std::u16string> labels;
    for (const ListLabel& each : computeListLabels(document))
        labels.push_back(each.text);
    CHECK(labels == std::vector<std::u16string>{u"3.", u"1.", u"4.", u"1."});
    CHECK(linesOf("-\n- - a\n") ==
          Lines{"ListParagraph 1.0: ", "ListParagraph 1.0: ", "ListParagraph 1.1: a"});
}

TEST_CASE("markdown reader: quotes and code") {
    CHECK(linesOf("> a\n>\n> > b\n\n```cpp\nint  x;\n\n  y\n```\n\n    old\n") ==
          Lines{"Quote: a", "Quote +2: b", "Code-cpp: int  x;//  y", "HTMLPreformatted: old"});
}

TEST_CASE("markdown reader: tabs in code stay tabs") {
    CHECK(linesOf("```\na\n\tb\n \tc\n```\n") == Lines{"HTMLPreformatted: a/\tb/ \tc"});
    CHECK(linesOf("- a\n\n  ```\n  \tb\n  ```\n")[1] == "HTMLPreformatted +1: \tb");
}

TEST_CASE("markdown reader: tables") {
    CHECK(linesOf("| a | b | c |\n|---|:-:|--:|\n| **d** | e\\|`f\\|` |\n") ==
          Lines{"|a|^b|>c|", "|<b:d>|^e|<c:f|>|>|", ": "});
    CHECK(linesOf("|a|\n|-|\n\n|b|\n|-|\n") == Lines{"|a|", ": ", "|b|", ": "});
}

TEST_CASE("markdown reader: HTML is text, and that is told") {
    CHECK(linesOf("<script>\n  x\n</script>\n\na<br>b") == Lines{": <script>/  x/</script>", ": a<br>b"});
    CHECK(told("a<br>b") == Lines{"HTML"});
}

TEST_CASE("markdown reader: what has no place in the document is told") {
    CHECK(linesOf("> - a\n> # b\n") == Lines{"ListParagraph 1.0: a", "Heading1: b"});
    CHECK(told("> - a\n") == Lines{"blocks inside of others"});
    CHECK(told("- # a\n") == Lines{"blocks inside of others"});
    CHECK(told("```a,b\nx\n```") == Lines{"the language of code"});
    CHECK(told("- a\n  - b\n\n    c\n\n> d\n>\n> > e\n").empty());
}

TEST_CASE("markdown reader: pictures come from the function that the caller gives, once each") {
    std::vector<std::string> asked;
    MarkdownImporter importer(defaultDocument(PageSize::A4), [&](std::string_view address) {
        asked.emplace_back(address);
        if (address != "a%20b.png")
            return Result<Image>(Error{ErrorCode::InvalidArgument, "no", {}});
        Image image;
        image.blob = Blob({std::byte{7}});
        image.pixelWidth = image.pixelHeight = 1;
        image.width = image.height = 1000;
        return Result<Image>(image);
    });
    const ImportResult result =
        readBy(importer, "![A *cat*](a%20b.png) ![x](https://e.example/b(1).png) "
                         "[![A](a%20b.png)](https://f.example) ![](../../secret.png)");
    CHECK(linesOf(body(result.document)) ==
          Lines{": {A cat} <p:![x](https://e.example/b%281%29.png)> <@https://f.example:{A}> "
                "<p:![](../../secret.png)>"});
    CHECK(asked == Lines{"a%20b.png", "https://e.example/b(1).png", "../../secret.png"});
    REQUIRE(result.form.pictures.size() == 1);
    CHECK(result.form.pictures[0].address == "a%20b.png");
    CHECK(detailsOf(result.report) == Lines{"https://e.example/b(1).png", "../../secret.png"});
    CHECK(result.report.items[0].code == LossCode::LinkedPicture);
    CHECK(told("![](a \"title\")") == Lines{"titles of pictures", "a"});
    CHECK(linesOf("![x](a.png)") == Lines{": <p:![x](a.png)>"}); // without one
}

TEST_CASE("markdown reader: encodings, as in plain text") {
    const ImportResult result = read("\xFF\xFE#\0 \0a\0\r\0\n\0"sv);
    CHECK(linesOf(body(result.document)) == Lines{"Heading1: a"});
    CHECK(result.form.encoding == TextEncoding::Utf16Little);
    CHECK(result.form.lineEnding == LineEnding::CrLf);
    CHECK(told("caf\xE9") == Lines{"read as Windows-1252, to be saved as UTF-8"});
    CHECK(refusal("a\0b"sv) == "it is not a text file");
}

TEST_CASE("markdown reader: the limits hold") {
    Limits limits;
    limits.textFile = 4;
    CHECK(refusal("12345", limits) == "the file: at most 4 bytes");
    limits = {};
    limits.document.blocks = 3;
    CHECK(refusal("a\n\nb\n\nc\n\nd", limits) == "paragraphs, tables, rows and cells: at most 3");
    CHECK(refusal("|a|b|\n|-|-|\n", limits) == "paragraphs, tables, rows and cells: at most 3");
    limits = {};
    limits.document.inlines = 3;
    CHECK(refusal("a*b*c*d*", limits) == "pieces of text: at most 3");
    limits = {};
    limits.document.tableColumns = 2;
    CHECK(refusal("|a|b|c|\n|-|-|-|\n", limits) == "table columns: at most 2");
}

TEST_CASE("markdown reader: a stopped read ends") {
    std::stop_source stop;
    MarkdownImporter importer(defaultDocument(PageSize::A4), [&](std::string_view) {
        stop.request_stop();
        return Result<Image>(Error{ErrorCode::InvalidArgument, "no", {}});
    });
    MemorySource source(bytesOf("![a](b)\n\nc"));
    CHECK_FALSE(importer.read(source, {}, stop.get_token()).ok());
}

TEST_CASE("markdown reader: deeply nested and hostile input takes no long time") {
    const std::vector<std::string> files{
        repeated("> ", 100'000) + "a",
        repeated("- ", 100'000) + "a",
        repeated("*a _b ", 100'000),
        repeated("**a ", 100'000) + repeated("b** ", 100'000),
        repeated("[", 100'000) + "a" + repeated("](b)", 100'000),
        repeated("![", 100'000) + "a" + repeated("](b)", 100'000),
        repeated("`a``b```c", 50'000),
        repeated("<a href=\"", 50'000),
        repeated("<!-- a", 50'000),
        repeated("[a](<b", 50'000),
        repeated("&amp", 100'000),
        repeated("~~a ~b", 100'000),
        repeated("1) a\n1. b\n", 100'000),
        "[a]: " + repeated("b", 10'000) + "\n\n" + repeated("[a] ", 100'000),
        repeated("| a ", 1000) + "\n" + repeated("|-", 1000) + "\n" + repeated("|\n", 900),
        repeated("  - a\n", 1000) + repeated("\\\n", 100'000),
    };
    for (std::size_t i = 0; i < files.size(); ++i) {
        CAPTURE(i);
        const auto start = std::chrono::steady_clock::now();
        MemorySource source(bytesOf(files[i]));
        const auto result = MarkdownImporter().read(source, {}, {});
        const auto time = std::chrono::steady_clock::now() - start;
        CAPTURE(std::chrono::duration_cast<std::chrono::milliseconds>(time).count());
        CHECK(time < std::chrono::seconds{30}); // a debug build on a CI machine takes ten times that of ours
        if (result.ok())
            CHECK(validate(result.value().document).empty());
    }
}
