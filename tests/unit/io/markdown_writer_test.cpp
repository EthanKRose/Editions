#include "io/markdown/markdown_exporter.h"
#include "io/markdown/markdown_importer.h"
#include "support/fields.h"
#include "support/text_files.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using Lost = std::vector<std::string>;

template <class... Parts> Document plain(Parts... parts) {
    Document result = doc(std::move(parts)...);
    const Document blank = readBy(MarkdownImporter(), "`with the styles`\n\n```\nof code\n```\n").document;
    result.styles = blank.styles;
    result.finalSection = blank.finalSection;
    return result;
}
WrittenText write(const Document& document, const ExportContext& context = {}) {
    return writtenBy(MarkdownExporter(), document, context);
}
// Of a document with only this, without the newline at the end, after checking that it reads as the same.
std::string line(const Paragraph& paragraph) {
    const Document document = plain(paragraph);
    const std::string file = write(document).file;
    MemorySource source(bytesOf(file));
    const auto check = verifyMarkdown(document, {}, source, {});
    CHECK((check.ok() ? "" : check.error().message) == "");
    CHECK(write(readBy(MarkdownImporter(), file).document).file == file);
    return file.substr(0, file.empty() ? 0 : file.size() - 1);
}
std::string line(std::u16string text) { return line(p(std::move(text))); }

// What a file becomes when it is saved.
std::string normal(std::string_view file) {
    const ImportResult result = readBy(MarkdownImporter(), file);
    ExportContext context;
    context.form = result.form;
    const std::string once = write(result.document, context).file;
    const ImportResult again = readBy(MarkdownImporter(), once);
    context.form = again.form;
    CHECK(write(again.document, context).file == once);
    return once;
}

RunProps italic() { return only(&RunProps::italic, true); }
RunProps code() { return only(&RunProps::style, "HTMLCode"); }

} // namespace

TEST_CASE("markdown writer: the normal form stays as it is") {
    for (const std::string_view file :
         {"",
          "# Title\n\nText with **bold**, _italic_, ~~old~~ and `code`.\n\nSecond line\\\nafter a break.\n",
          "- a\n- b\n  - c\n    1. d\n    2. e\n\n  more of b\n\n  ```sh\n  make\n\n    x\n  ```\n- f\n",
          "3. a\n4. b\n\n1) c\n2) d\n", "> a\n>\n> > b\n>\n> c\n", "---\n",
          "| a | b | c |\n| --- | :---: | ---: |\n| 1 |  | x\\|y |\n\nafter\n",
          "```cpp\nint x;\n```\n\n````\n```\n````\n", "[a **b**](https://e.example/?a=1&b=2 \"tip\")\n",
          "[a](#place) ![pic](a.png)![](b.png)\n", "[![badge](https://e.example/a.svg)](https://e.example)\n",
          "- [ ] to do\n- [x] done\n", "**bold _both_** _slanted_**fat**\n"}) {
        CAPTURE(file);
        CHECK(normal(file) == file);
    }
}

TEST_CASE("markdown writer: other ways to write the same become the normal one") {
    CHECK(normal("a\nb\n\n* c\n+ d\n\ne\n---\n") == "a b\n\n- c\n- d\n\n## e\n");
    CHECK(normal("*a* __b__\n") == "_a_ **b**\n");
    CHECK(normal("<b>x</b> 5 < 6\n") == "\\<b>x\\</b> 5 < 6\n");
    CHECK(normal("\xEF\xBB\xBF# a\r\n\r\nb") == "\xEF\xBB\xBF# a\r\n\r\nb\r\n");
}

TEST_CASE("markdown writer: characters that would be markup are escaped") {
    CHECK(line(u"*a* _b_ `c` ~d~ [e](f) \\ <g> &amp; & AT&T") ==
          "\\*a\\* \\_b_ \\`c\\` \\~d\\~ \\[e\\](f) \\ \\<g> \\&amp; & AT&T");
    CHECK(line(u"# a") == "\\# a");
    CHECK(line(u"- a") == "\\- a");
    CHECK(line(u"+") == "\\+");
    CHECK(line(u"> a") == "\\> a");
    CHECK(line(u"12. a") == "12\\. a");
    CHECK(line(u"3) a") == "3\\) a");
    CHECK(line(u"3.14") == "3.14");
    CHECK(line(u"| a |") == "\\| a |");
    CHECK(line(u"a\n===\n---\n1.") == "a\\\n\\===\\\n\\---\\\n1\\.");
    CHECK(line(u"  a \n\tb ") == "&#32; a&#32;\\\n&#9;b&#32;");
    CHECK(line(u"\na\n\nb\n") == "&#10;a&#10;&#10;b&#10;");
    CHECK(line(u"[x]: y") == "\\[x\\]: y");
    CHECK(line(u"~~~") == "\\~\\~\\~");
}

TEST_CASE("markdown writer: formatting that touches letters or spaces") {
    CHECK(line(p({r(u"a"), r(u"b", bold()), r(u"c")})) == "a**b**c");
    CHECK(line(p({r(u"a"), r(u"b", italic()), r(u"c")})) == "&#97;_b_&#99;");
    CHECK(line(p({r(u"\u007F"), r(u"b", italic())})) ==
          "&#127;_b_"); // no punctuation, unlike the rest of ASCII
    CHECK(line(p({r(u"a"), r(u"(b)", bold()), r(u"c")})) == "&#97;**(b)**&#99;");
    CHECK(line(p({r(u"a"), r(u" b ", bold()), r(u"c")})) == "a **b** c");
    CHECK(line(p({r(u"a "), r(u"  ", bold()), r(u"c")})) == "a   c");
    CHECK(line(p({r(u"\u8FD9\u662F"), r(u"\u91CD\u8981", bold()), r(u"\u7684")})) ==
          toUtf8(u"\u8FD9\u662F**\u91CD\u8981**\u7684"));
    RunProps both = bold();
    both.italic = true;
    CHECK(line(p({r(u"a", bold()), r(u"b", both), r(u"c", italic())})) == "**&#97;_b_**_c_");
    // The b is an entity because of what follows it, so the a before it has to be one as well.
    CHECK(line(p({r(u"a"), r(u"b", bold()), r(u"c", both)})) == "&#97;**&#98;_c_**");
    CHECK(line(p({r(u"a`b", code()), r(u" "), r(u"`", code())})) == "``a`b`` `` ` ``");
    CHECK(line(p({r(u"a\nb", code())})) == "`a`\\\n`b`");
    CHECK(line(p({r(std::u16string(40, u'`'), code())})).starts_with("\\`"));
}

TEST_CASE("markdown writer: a heading takes no bold of its own, and all of it is in one line") {
    Paragraph heading = p({r(u"a\nb #", bold())});
    heading.props = ref(only(&ParagraphProps::style, "Heading2"));
    CHECK(line(heading) == "## a&#10;b \\#");
}

TEST_CASE("markdown writer: links and their addresses") {
    const auto link = [](std::u16string url, std::u16string anchor = {}) {
        Piece piece = r(u"x");
        piece.run.link = ref(Link{std::move(url), std::move(anchor), {}});
        return p({r(u"!"), piece});
    };
    CHECK(line(link(u"a b(c)")) == "\\![x](<a b(c)>)");
    CHECK(line(link(u"a\\<&lt;\n")) == "\\![x](<a\\\\\\<\\&lt;%0A>)");
    CHECK(line(link(u"https://e.example", u"p")) == "\\![x](https://e.example#p)");
    CHECK(line(link(u"")) == "!x");
    // This would be the definition of a link, and no text at all.
    Piece piece = r(u"a]:b", code());
    piece.run.link = ref(Link{u"u", {}, {}});
    CHECK(line(p({piece})) == "[a\\]:b](u)");
}

TEST_CASE("markdown writer: a picture has the address it was read from, or else is lost") {
    Image image;
    image.blob = Blob({std::byte{7}});
    image.altText = u"A cat [1]";
    const Document document = plain(p({r(u"see "), obj(image)}));
    CHECK(write(document).file == "see A cat [1]\n");
    CHECK(write(document).lost == Lost{"pictures"});
    ExportContext context;
    context.form.pictures = {{image.blob, "a%20b.png"}};
    const WrittenText written = write(document, context);
    CHECK(written.file == "see ![A cat \\[1\\]](a%20b.png)\n");
    CHECK(written.lost == Lost{});
    MemorySource source(bytesOf(written.file));
    CHECK(verifyMarkdown(document, context, source, {}).ok());
}

TEST_CASE("markdown writer: numbers of lists are those that the document shows") {
    const Document blank = defaultDocument(PageSize::Letter);
    const auto listed = [](std::u16string text, std::uint64_t list, std::uint32_t level) {
        Paragraph result = p(std::move(text));
        ParagraphProps props;
        props.numbering = NumId{list};
        props.numberingLevel = level;
        result.props = ref(props);
        return result;
    };
    Document document = plain(listed(u"a", 1, 0), p(u"between"), listed(u"b", 1, 0), listed(u"c", 1, 1),
                              listed(u"d", 2, 1), listed(u"", 1, 0), p(u"end"));
    Numbering numbering;
    NumberingLevel first, second, bullet;
    first.text = u"%1.";
    second.level = 1;
    second.format = NumberFormat::LowerLetter;
    second.text = u"%2)";
    bullet.level = 1;
    bullet.format = NumberFormat::Bullet;
    numbering.abstracts.push_back({AbstractNumId{1}, {first, second}, {}, {}, {}});
    numbering.abstracts.push_back({AbstractNumId{2}, {bullet}, {}, {}, {}});
    numbering.instances.push_back({NumId{1}, AbstractNumId{1}, {}});
    numbering.instances.push_back({NumId{2}, AbstractNumId{2}, {}});
    document.numbering = ref(numbering);
    const WrittenText written = write(document);
    CHECK(written.file == "1. a\n\nbetween\n\n2. b\n   1. c\n\n   - d\n3.\n\nend\n");
    CHECK(written.lost == Lost{"numbers of lists other than 1, 2, 3"});
}

TEST_CASE("markdown writer: each kind of thing that is lost is told once") {
    Paragraph centered = p({r(u"big", only(&RunProps::size, fromPoints(20))), r(u" "),
                            r(u"red", only(&RunProps::color, Color{false, 0xFF0000}))});
    centered.props = ref(only(&ParagraphProps::alignment, Alignment::Center));
    Cell wide = cell(p(u"a"), p(u"b"));
    wide.props = ref(only(&CellProps::gridSpan, 2));
    Table merged = table(row(wide), row(cell(table(row(cell(p(u"in")))), p()), cell(p(u"d"))));
    merged.grid.assign(2, 1000);
    const WrittenText written = write(plain(centered, merged, p({obj(Break{}), r(u"x")})));
    CHECK(written.file == "big red\n\n| a&#10;b |  |\n| --- | --- |\n| in | d |\n\nx\n");
    CHECK(written.lost == Lost{"formatting of text", "formatting of paragraphs", "merged cells",
                               "blocks inside of cells", "page breaks"});
}

TEST_CASE("markdown writer: the check finds another text") {
    MemorySource source(bytesOf("b"));
    CHECK_FALSE(verifyMarkdown(plain(p(u"a")), {}, source, {}).ok());
}

TEST_CASE("markdown writer: signs are not escaped where they cannot be markup") {
    CHECK(line(u"a_b __c d__ e_") == "a_b \\_\\_c d__ e\\_");
    CHECK(line(p({r(u"a_, b_ c", italic())})) == "_a\\_, b\\_ c_"); // would end it
    CHECK(line(p({r(u"a_b", italic()), r(u" c")})) == "_a_b_ c");
    CHECK(line(u"[a] [b [c]] [^1]") == "[a] [b [c]] [^1]");
    CHECK(line(u"[a][b] [c](d) [e] (f) [g") == "[a][b] \\[c\\](d) [e] (f) \\[g");
    CHECK(line(p({r(u"[a]"), r(u"(b)", bold())})) == "\\[a\\]**(b)**");
    CHECK(line(u"[^1]: two words") == "[^1]: two words");
    CHECK(line(u"[^1]: u") == "\\[^1\\]: u");
    CHECK(line(u"[^1]: u \"title\"") == "\\[^1\\]: u \"title\"");
    CHECK(line(u"\\alpha \\{ \\") == "\\alpha \\\\{ \\\\");
}

TEST_CASE("markdown writer: paragraphs of one style of code that follow one another are one block") {
    const auto codeLine = [](std::u16string text, StyleId style = "HTMLPreformatted", Emu indent = 0) {
        Paragraph result = p(std::move(text));
        ParagraphProps props = only(&ParagraphProps::style, std::move(style));
        if (indent > 0)
            props.indentStart = indent;
        result.props = ref(props);
        return result;
    };
    const auto file = [](const Document& document) {
        const std::string result = write(document).file;
        MemorySource source(bytesOf(result));
        CHECK(verifyMarkdown(document, {}, source, {}).ok());
        CHECK(normal(result) == result);
        return result;
    };
    CHECK(file(plain(codeLine(u"a"), codeLine(u""), codeLine(u"  b```"), codeLine(u""))) ==
          "````\na\n\n  b```\n\n````\n");
    CHECK(file(plain(codeLine(u"a"), p(u""), codeLine(u"b"))) == "```\na\n```\n\n```\nb\n```\n");
    CHECK(file(plain(codeLine(u"a"), p(u"c"), codeLine(u"b"))) == "```\na\n```\n\nc\n\n```\nb\n```\n");
    // A long one, line by line.
    std::vector<Block> many;
    for (std::uint64_t i = 1; i <= 20'000; ++i) {
        Paragraph each = codeLine(u"some code");
        each.id = {i};
        many.push_back(block(std::move(each)));
    }
    CHECK(write(withBody(plain(), BlockList(many))).file.size() == 20'000 * 10 + 8);
}

TEST_CASE("markdown writer: signs are the characters that they show, or are told as lost") {
    const auto sign = [](char16_t code, const std::u16string& font) {
        return p({r(std::u16string(1, code), only(&RunProps::symbolFont, font))});
    };
    CHECK(line(sign(u'\uF0FC', u"Wingdings")) == "\u2713");
    CHECK(line(sign(u'\uF02A', u"Symbol")) == "\u2217");
    CHECK(write(plain(sign(u'\uF0FC', u"Wingdings"))).lost.empty());
    CHECK(write(plain(sign(u'\uF0FC', u"Webdings"))).lost == Lost{"signs that only their own font has"});
}

TEST_CASE("markdown writer: fields have the pages of the finished layout") {
    const Document document = plain(p({r(u"x"), field(FieldKind::PageRef, u"PAGEREF a", u"a", u"1")}));
    ExportContext context;
    context.pageValues[{std::get<Ref<Paragraph>>(*body(document).begin())->id, 1}] = {u"77", false};
    const std::string file = write(document, context).file;
    CHECK(file == "x77\n");
    MemorySource source(bytesOf(file));
    CHECK(verifyMarkdown(document, context, source, {}).ok());
}

TEST_CASE("markdown writer: a file that could not be opened again is not written") {
    Row first;
    first.cells.assign(1000, ref(cell(p())));
    Table wide = table(first);
    wide.rows.resize(25'000, ref(row(cell(p(u"a")))));
    MemorySink sink;
    const auto result = MarkdownExporter().write(plain(wide), {}, sink, {});
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().message == "the file: at most 64 MB");
    CHECK(sink.bytes().empty());
}
