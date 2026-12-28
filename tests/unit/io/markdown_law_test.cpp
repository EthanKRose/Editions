#include "io/markdown/markdown_exporter.h"
#include "io/markdown/markdown_importer.h"
#include "property/start_document.h"
#include "support/text_files.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using Random = std::mt19937;

bool oneIn(Random& random, unsigned count) { return random() % count == 0; }

std::u16string someText(Random& random) {
    static const std::vector<std::u16string> pieces{u"word",   u"a",      u"B",
                                                    u" ",      u"  ",     u"\t",
                                                    u"\n",     u"*",      u"**",
                                                    u"_",      u"`",      u"``",
                                                    u"~~",     u"~",      u"[",
                                                    u"]",      u"](x)",   u"(",
                                                    u")",      u"<",      u"<b>",
                                                    u">",      u"#",      u"# ",
                                                    u"-",      u"---",    u"- ",
                                                    u"+ ",     u"=",      u"===",
                                                    u"1.",     u"2)",     u".",
                                                    u"|",      u":",      u":-",
                                                    u"&",      u"&amp;",  u"&#",
                                                    u"32;",    u"\\",     u"!",
                                                    u"\"",     u"'",      u"[ ] ",
                                                    u"\u00E9", u"\u4E2D", u"\u3002",
                                                    u"\u00A0", u"\u2003", u"\U0001F600",
                                                    u"\u0301", u"$",      u"^",
                                                    u"{",      u"@",      u"http://x.example",
                                                    u"\u201C", u"\u2028", u"0",
                                                    u"[^1]",   u"[0]",    u"[word]",
                                                    u"]:",     u" u",     u"a_b",
                                                    u"\\a",    u"[[x]]"};
    std::u16string result;
    for (std::size_t left = random() % 5; left > 0; --left)
        result += pieces[random() % pieces.size()];
    return result;
}

Paragraph someParagraph(Random& random) {
    std::vector<Piece> pieces;
    for (std::size_t left = random() % 6; left > 0; --left) {
        RunProps props;
        if (oneIn(random, 3))
            props.bold = true;
        if (oneIn(random, 3))
            props.italic = true;
        if (oneIn(random, 5))
            props.strike = true;
        if (oneIn(random, 5))
            props.style = "HTMLCode";
        Piece piece = r(someText(random), props);
        if (oneIn(random, 6))
            piece.run.link = ref(Link{oneIn(random, 8) ? u"" : someText(random), someText(random),
                                      oneIn(random, 2) ? u"" : someText(random)});
        else if (oneIn(random, 4) && !pieces.empty())
            piece.run.link = pieces.back().run.link;
        pieces.push_back(piece);
    }
    return p(pieces);
}

Document someDocument(Random& random) {
    static const std::vector<StyleId> styles{"Heading1", "Heading3",      "Heading6",
                                             "Quote",    "Title",         "HTMLPreformatted",
                                             "Code-x",   "ListParagraph", "Normal"};
    static const Document blank = [] { // with all the styles that the reader makes
        const std::string_view all = "> a\n\n```x\nb\n```\n\n```\nb\n```\n\n`c`\n\n![d](e)\n\n- f\n\n1. g\n";
        return readBy(MarkdownImporter(), all).document;
    }();
    std::vector<Block> list;
    std::uint64_t id = 1;
    const auto add = [&](Paragraph paragraph) {
        paragraph.id = {id++};
        return block(std::move(paragraph));
    };
    Numbering numbering = *blank.numbering;
    for (std::uint64_t each = 3; each <= 5; ++each)
        numbering.instances.push_back({NumId{each}, numbering.abstracts[each == 3 ? 0 : 1].id, {}});
    for (std::size_t left = random() % 12; left > 0; --left) {
        Paragraph paragraph = someParagraph(random);
        ParagraphProps props;
        if (oneIn(random, 2)) {
            props.style = "ListParagraph";
            props.numbering = NumId{1 + random() % 5};
            props.numberingLevel = static_cast<std::uint32_t>(random() % 4);
        } else if (oneIn(random, 2)) {
            props.style = styles[random() % styles.size()];
            if (oneIn(random, 2))
                props.indentStart = fromPoints(36) * static_cast<Emu>(random() % 4);
        } else if (oneIn(random, 8)) {
            props.borderBottom = Border{BorderStyle::Single, 4, 0, {}};
        }
        paragraph.props = ref(props);
        if (!oneIn(random, 8)) {
            list.push_back(add(std::move(paragraph)));
            continue;
        }
        Table made;
        made.id = {id++};
        const std::size_t columns = 1 + random() % 3;
        made.grid.assign(columns, fromPoints(72));
        for (std::size_t rows = 1 + random() % 3; rows > 0; --rows) {
            Row line;
            line.id = {id++};
            for (std::size_t column = 0; column < columns; ++column) {
                Cell cell;
                cell.id = {id++};
                Paragraph content = someParagraph(random);
                content.props = ref(only(&ParagraphProps::alignment, static_cast<Alignment>(random() % 3)));
                cell.children = BlockList(std::vector<Block>{add(std::move(content))});
                line.cells.push_back(ref(std::move(cell)));
            }
            made.rows.push_back(ref(std::move(line)));
        }
        list.push_back(block(std::move(made)));
    }
    list.push_back(add(someParagraph(random)));
    Document result = withBody(blank, BlockList(list));
    result.numbering = ref(std::move(numbering));
    return result;
}

// Three lines from both, the last of which is the first that is another one. Empty: there is none.
std::string differenceOf(const std::string& a, const std::string& b) {
    const auto [at, there] = std::ranges::mismatch(a, b);
    if (at == a.end() && there == b.end())
        return "";
    std::size_t start = static_cast<std::size_t>(at - a.begin());
    for (int i = 0; i < 3 && start > 0; ++i)
        start = a.rfind('\n', start - 1) == std::string::npos ? 0 : a.rfind('\n', start - 1);
    const auto end = static_cast<std::size_t>(at - a.begin());
    const auto part = [&](const std::string& text) {
        return text.substr(start, text.find('\n', end) - start);
    };
    return part(a) + "\n   instead of\n" + part(b);
}

void checkLaw(const Document& document, const std::string& definitions = {}) {
    REQUIRE(validate(document).empty());
    ExportContext context;
    context.form.definitions = definitions;
    const std::string once = writtenBy(MarkdownExporter(), document, context).file;
    CAPTURE(once);
    MemorySource source(bytesOf(once));
    const auto check = verifyMarkdown(document, context, source, {});
    CHECK((check.ok() ? "" : check.error().message) == "");
    const std::string twice =
        writtenBy(MarkdownExporter(), readBy(MarkdownImporter(), once).document, context).file;
    REQUIRE(differenceOf(twice, once) == "");
}

} // namespace

TEST_CASE("markdown law: what is written, read and written again is the same") {
    for (std::uint32_t seed = 0; seed < 10 * std::uint32_t{DE_PROPERTY_SEQUENCES}; ++seed) {
        CAPTURE(seed);
        Random random(seed);
        checkLaw(someDocument(random), seed % 4 == 0 ? "[word]: u\n[0]: v\n[a.]: w\n" : "");
    }
}

TEST_CASE("markdown law: also of documents with everything that a .docx file can have") {
    for (std::uint32_t seed = 0; seed < std::uint32_t{DE_PROPERTY_SEQUENCES}; ++seed) {
        CAPTURE(seed);
        checkLaw(property::startDocument(seed));
    }
}
