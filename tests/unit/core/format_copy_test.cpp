#include "core/commands/format_copy.h"

#include "core/commands/format.h"
#include "core/commands/list.h"
#include "core/commands/styles.h"
#include "core/commands/text.h"
#include "core/derived/list_labels.h"
#include "core/style/default_document.h"
#include "core/style/resolver.h"
#include "support/commands.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Copying a format from one place to another, clearing it, indents and what toolbars ask (SPEC 5.5, 10).
namespace de::test::format_copy {

namespace {

// Three paragraphs in the styles of a new document: a heading, two of plain text, one of them with a word in
// red italics.
Document styled() {
    Paragraph heading = p(u"Heading");
    heading.id = {1};
    ParagraphProps centered;
    centered.style = "Heading1";
    centered.alignment = Alignment::Center;
    heading.props = ref(centered);
    Paragraph plain = p(u"plain words");
    plain.id = {2};
    RunProps red;
    red.italic = true;
    red.color = Color{false, 0xFF0000};
    red.language = "de-DE";
    Paragraph mixed = p({r(u"some "), r(u"red", red), r(u" end")});
    mixed.id = {3};
    return withBody(defaultDocument(PageSize::A4), blocks(heading, plain, mixed));
}

const Paragraph& at(const Editor& editor, std::size_t index) {
    return get<Paragraph>(body(editor.document()), index);
}
RunProps lookOf(const Editor& editor, std::size_t index, std::size_t run) {
    const Paragraph& paragraph = at(editor, index);
    return *StyleResolver().run(editor.document(), paragraph.props, paragraph.runs.at(run).props);
}
void select(Editor& editor, Position anchor, Position head) {
    REQUIRE(editor.setSelection({anchor, head}).ok());
}

} // namespace

TEST_CASE("text gets the look of the text that was copied, with no more of its own than it needs") {
    Editor editor(styled());
    select(editor, {{1}, 2}, {{1}, 5});
    const CopiedFormat heading = copyFormat(editor.context());
    select(editor, {{2}, 0}, {{2}, 5}); // a word
    REQUIRE(editor.run(pasteFormat(editor.context(), heading)).ok());
    REQUIRE(at(editor, 1).runs.size() == 2);
    CHECK(lookOf(editor, 1, 0) == lookOf(editor, 0, 0));
    CHECK(at(editor, 1).runs[0].props->bold == true);
    CHECK(at(editor, 1).runs[0].props->size == fromPoints(16));
    CHECK_FALSE(at(editor, 1).runs[0].props->italic.has_value());
    CHECK_FALSE(at(editor, 1).runs[0].props->fontAscii.has_value());
    CHECK_FALSE(at(editor, 1).props->alignment.has_value()); // only a part of the paragraph
    // Back: the text of the heading looks like plain text, without another style.
    select(editor, {{2}, 7}, {{2}, 7}); // a caret copies as well
    const CopiedFormat plain = copyFormat(editor.context());
    select(editor, {{1}, 0}, {{1}, 4});
    REQUIRE(editor.run(pasteFormat(editor.context(), plain)).ok());
    CHECK(lookOf(editor, 0, 0) == lookOf(editor, 1, 1));
    CHECK(at(editor, 0).props->style == "Heading1");
    REQUIRE(editor.undo());
    REQUIRE(editor.undo());
    CHECK(editor.document() == styled());
}

TEST_CASE("a copied format outlives its style and its list") {
    Editor editor(styled());
    Style mine;
    mine.kind = StyleKind::Paragraph;
    mine.name = u"Mine";
    mine.run = ref(only(&RunProps::bold, true));
    REQUIRE(editor.run(createStyle(editor.context(), mine).value()).ok());
    const StyleId id = editor.document().styles->styles.back()->id;
    select(editor, {{2}, 0}, {{2}, 11});
    REQUIRE(editor.run(applyStyle(editor.context(), id).value()).ok());
    REQUIRE(editor
                .run(applyParagraphProps(
                    editor.context(), ParagraphPropsPatch().set(&ParagraphProps::alignment, Alignment::End)))
                .ok());
    const CopiedFormat styledFormat = copyFormat(editor.context());
    REQUIRE(editor.run(deleteStyle(editor.context(), id).value()).ok());
    select(editor, {{1}, 0}, {{1}, 7});
    REQUIRE(editor.run(pasteFormat(editor.context(), styledFormat)).ok());
    CHECK_FALSE(at(editor, 0).props->style.has_value());
    CHECK(at(editor, 0).props->alignment == Alignment::End);
    CHECK(lookOf(editor, 0, 0).bold == true); // the look that was copied stays

    REQUIRE(editor.run(startList(editor.context(), ListKind::Numbered)).ok());
    const CopiedFormat listed = copyFormat(editor.context());
    REQUIRE(editor.undo());
    select(editor, {{2}, 0}, {{2}, 11});
    REQUIRE(editor.run(pasteFormat(editor.context(), listed)).ok()); // it was refused
    CHECK_FALSE(at(editor, 1).props->numbering.has_value());
    CHECK_FALSE(at(editor, 1).props->numberingLevel.has_value());
}

TEST_CASE("a copied format outlives a character style") {
    Editor editor(styled());
    Style mine;
    mine.kind = StyleKind::Character;
    mine.name = u"Mine";
    mine.run = ref(only(&RunProps::bold, true));
    REQUIRE(editor.run(createStyle(editor.context(), mine).value()).ok());
    const StyleId id = editor.document().styles->styles.back()->id;
    select(editor, {{2}, 0}, {{2}, 5});
    REQUIRE(editor.run(applyStyle(editor.context(), id).value()).ok());
    const CopiedFormat format = copyFormat(editor.context());
    REQUIRE(editor.run(deleteStyle(editor.context(), id).value()).ok());
    select(editor, {{1}, 0}, {{1}, 7});
    REQUIRE(editor.run(pasteFormat(editor.context(), format)).ok());
    CHECK_FALSE(at(editor, 0).runs[0].props->style.has_value());
    CHECK(lookOf(editor, 0, 0).bold == true);
}

TEST_CASE("the format of selected cells is that of the first one, whatever corner the selection starts at") {
    const Marked marked = parse(u"{} T(c{*a*}|{lo[ng} / {]b}|{$d$}) {}");
    Editor editor(marked.document);
    select(editor, marked.selection.anchor, marked.selection.head);
    const CopiedFormat format = copyFormat(editor.context());
    CHECK(format.text.bold == true);
    CHECK(format.paragraph.alignment == Alignment::Center);
}

TEST_CASE("changed tab stops leave the others of each paragraph as they are") {
    const auto stop = [](int points, TabKind kind = TabKind::Start) {
        return TabStop{fromPoints(points), kind, TabLeader::None};
    };
    Document document = styled();
    StyleSheet sheet = *document.styles;
    for (Ref<Style>& each : sheet.styles)
        if (each->id == "Heading1") {
            Style style = *each;
            style.paragraph = ref(only(&ParagraphProps::tabs, std::vector{stop(100), stop(200)}));
            each = ref(std::move(style));
        }
    document.styles = ref(std::move(sheet));
    Editor editor(document);
    select(editor, {{2}, 0}, {{2}, 0});
    REQUIRE(editor.run(changeTabStops(editor.context(), {stop(50)})).ok());
    select(editor, {{1}, 0}, {{2}, 3});
    REQUIRE(editor.run(changeTabStops(editor.context(), {stop(300, TabKind::End), stop(100, TabKind::Clear)}))
                .ok());
    using Stops = std::vector<TabStop>;
    CHECK(at(editor, 0).props->tabs == Stops{stop(100, TabKind::Clear), stop(300, TabKind::End)});
    CHECK(at(editor, 1).props->tabs == Stops{stop(50), stop(300, TabKind::End)}); // nothing to clear there
    CHECK(StyleResolver().paragraph(editor.document(), at(editor, 0).props)->tabs ==
          Stops{stop(200), stop(300, TabKind::End)});
    select(editor, {{2}, 0}, {{2}, 0});
    REQUIRE(
        editor.run(changeTabStops(editor.context(), {stop(50, TabKind::Clear), stop(300, TabKind::Clear)}))
            .ok());
    CHECK(!at(editor, 1).props->tabs);
    REQUIRE((editor.undo() && editor.undo() && editor.undo()));
    CHECK(editor.document() == document);
}

TEST_CASE("whole paragraphs get the formatting of the paragraph too") {
    Editor editor(styled());
    select(editor, {{1}, 0}, {{1}, 7});
    const CopiedFormat heading = copyFormat(editor.context());
    select(editor, {{2}, 0}, {{3}, 3}); // all of the one, and a part of the other
    REQUIRE(editor.run(pasteFormat(editor.context(), heading)).ok());
    CHECK(*at(editor, 1).props == *at(editor, 0).props);
    CHECK(*at(editor, 1).runs[0].props == RunProps{}); // the style says it all
    CHECK(*at(editor, 1).mark.props == RunProps{});
    CHECK_FALSE(at(editor, 2).props->style.has_value());
    CHECK(lookOf(editor, 2, 0) == lookOf(editor, 0, 0));
    REQUIRE(editor.undo());
    CHECK(editor.document() == styled());
}

TEST_CASE("the language, the direction and unknown properties of text are not copied") {
    Editor editor(styled());
    select(editor, {{1}, 0}, {{1}, 3});
    const CopiedFormat heading = copyFormat(editor.context());
    select(editor, {{3}, 5}, {{3}, 8});
    REQUIRE(editor.run(pasteFormat(editor.context(), heading)).ok());
    REQUIRE(at(editor, 2).runs.size() == 3);
    CHECK(at(editor, 2).runs[1].props->language == "de-DE");
    CHECK_FALSE(at(editor, 2).runs[1].props->color.has_value());
}

TEST_CASE("the font of a sign stays with the sign, whatever is done around it") {
    Document document = styled();
    RunProps sign;
    sign.symbolFont = u"Wingdings";
    sign.size = fromPoints(20);
    Paragraph line = p({r(u"\uF0FC", sign), r(u" end")});
    line.id = {4};
    document = withBody(document, blocks(line));
    Editor editor(document);
    const auto fontAt = [&](std::size_t run) { return at(editor, 0).runs.at(run).props->symbolFont; };

    select(editor, {{4}, 0}, {{4}, 1});
    const CopiedFormat copied = copyFormat(editor.context());
    REQUIRE(editor.run(clearFormat(editor.context())).ok());
    CHECK(fontAt(0) == u"Wingdings");
    CHECK_FALSE(at(editor, 0).runs[0].props->size.has_value());
    REQUIRE(editor.undo());
    select(editor, {{4}, 2}, {{4}, 5});
    REQUIRE(editor.run(pasteFormat(editor.context(), copied)).ok());
    CHECK(at(editor, 0).runs.back().props->size == fromPoints(20));
    CHECK_FALSE(at(editor, 0).runs.back().props->symbolFont.has_value());
    REQUIRE(editor.undo());

    // Text that is typed behind it, in front of it or in its place is ordinary text of its size.
    for (const auto& [from, to] : {std::pair{0U, 0U}, std::pair{1U, 1U}, std::pair{0U, 1U}}) {
        CAPTURE(from, to);
        select(editor, {{4}, from}, {{4}, to});
        REQUIRE(editor.run(insertText(editor.context(), u"x")).ok());
        const std::size_t typed = from == 1 ? 1 : 0;
        CHECK_FALSE(fontAt(typed).has_value());
        CHECK(at(editor, 0).runs[typed].props->size == fromPoints(20));
        REQUIRE(editor.undo());
    }
}

TEST_CASE("at a caret, a copied format is for what is typed next") {
    Editor editor(styled());
    select(editor, {{3}, 6}, {{3}, 6});
    const CopiedFormat red = copyFormat(editor.context());
    CHECK(red.text.italic == true);
    select(editor, {{2}, 5}, {{2}, 5});
    const Transaction made = pasteFormat(editor.context(), red);
    CHECK(made.steps.empty());
    REQUIRE(editor.run(made).ok());
    REQUIRE(editor.run(insertText(editor.context(), u"x")).ok());
    CHECK(at(editor, 1).runs.at(1).props->italic == true);
    CHECK(at(editor, 1).runs.at(1).props->color == Color{false, 0xFF0000});
}

TEST_CASE("clearing a format leaves styles of paragraphs, lists, links and tracked changes") {
    check(u"{a[*b*]c}", clearFormat, u"{a[b]c}");
    check(u"{a[*_b_*]c}", clearFormat, u"{a[_b_]c}");
    check(u"{*a^b*}", clearFormat, u"{*a^b*}");  // for what is typed next
    check(u"c{^}b", clearFormat, u"{^}");        // an empty paragraph is selected as a whole
    check(u"Hc{[*a*]}", clearFormat, u"H{[a]}"); // all of it
    check(u"Hc{[*a*b]c}", clearFormat, u"Hc{[ab]c}");
    check(u"cn1l2{[*a*} c{]b}", clearFormat, u"n1l2{[a} c{]b}");
    check(u"{a[*b*]c}", clearFormat, u"{a[\"b\"]c}", StoryKind::Body, u"Ann");
    check(u"c{[a]}", clearFormat, u"{[a]}p", StoryKind::Body, u"Ann");
}

TEST_CASE("clearing a format takes the character style and keeps the language") {
    Editor editor(styled());
    select(editor, {{3}, 0}, {{3}, 12});
    REQUIRE(editor.run(applyStyle(editor.context(), "Hyperlink").value()).ok());
    REQUIRE(editor.run(clearFormat(editor.context())).ok());
    REQUIRE(at(editor, 2).runs.size() == 3);
    CHECK(*at(editor, 2).runs[0].props == RunProps{});
    RunProps german;
    german.language = "de-DE";
    CHECK(*at(editor, 2).runs[1].props == german);
}

TEST_CASE("indents move by half an inch, and list items by a level") {
    const auto by = [](int steps) {
        return [steps](const EditContext& c) { return changeIndent(c, steps); };
    };
    Editor editor(styled());
    select(editor, {{2}, 0}, {{3}, 2});
    const auto indents = [&editor] {
        std::vector<std::optional<Emu>> result;
        result.reserve(3);
        for (std::size_t i = 0; i < 3; ++i)
            result.push_back(at(editor, i).props->indentStart);
        return result;
    };
    using Indents = std::vector<std::optional<Emu>>;
    REQUIRE(editor.run(by(1)(editor.context())).ok());
    CHECK(indents() == Indents{{}, fromPoints(36), fromPoints(36)});
    select(editor, {{2}, 0}, {{2}, 0});
    REQUIRE(editor.run(by(1)(editor.context())).ok());
    select(editor, {{2}, 0}, {{3}, 2});
    REQUIRE(editor.run(by(-1)(editor.context())).ok());
    CHECK(indents() == Indents{{}, fromPoints(36), Emu{0}});
    CHECK(by(-1000)(editor.context()).steps.size() == 1);
    REQUIRE(editor.run(by(2147483647)(editor.context())).ok());
    CHECK(indents() == Indents{{}, fromPoints(36.0 * 44), fromPoints(36.0 * 44)}); // the widest page
    check(u"n1l1{a[b} n1l0{c]d}", by(-1), u"n1l0{a[b} n1l0{c]d}");
    check(u"n1{^a}", by(1), u"n1l1{^a}");
}

TEST_CASE("a selection can start where the text of a list item does") {
    const auto starts = [](std::u16string_view text) {
        const Marked marked = parse(text);
        return startsListItem(marked.document, marked.selection);
    };
    CHECK(starts(u"n1{^a}"));
    CHECK(starts(u"n1{]ab[} {c}")); // backwards
    CHECK(starts(u"L{^a}"));
    CHECK(starts(u"n1{<1^a>1}")); // only a marker is before it
    CHECK_FALSE(starts(u"n1{a^}"));
    CHECK_FALSE(starts(u"{^a}"));
    CHECK_FALSE(starts(u"n0{^a}"));
}

TEST_CASE("a selection can touch several list items") {
    const auto touches = [](std::u16string_view text) {
        const Marked marked = parse(text);
        return touchesListItems(marked.document, marked.selection);
    };
    CHECK(touches(u"n1{a[b} n1{c]d}"));
    CHECK(touches(u"n1{a]b} {x} n1{c[d}"));
    CHECK_FALSE(touches(u"n1{a[b]c} n1{d}"));
    CHECK_FALSE(touches(u"n1{a[b} {c]d}"));
    CHECK_FALSE(touches(u"n1{a^b}"));
}

TEST_CASE("a multilevel list shows the numbers of all levels") {
    Editor editor(parse(u"{[a} {b} {c]}").document);
    select(editor, {{1}, 0}, {{3}, 1});
    REQUIRE(editor.run(startList(editor.context(), ListKind::Multilevel)).ok());
    CHECK(textLookOf(editor.context()).list == ListKind::Multilevel);
    select(editor, {{2}, 0}, {{3}, 1});
    REQUIRE(editor.run(changeListLevel(editor.context(), 1)).ok());
    select(editor, {{3}, 0}, {{3}, 1});
    REQUIRE(editor.run(changeListLevel(editor.context(), 1)).ok());
    std::vector<std::u16string> labels;
    for (const ListLabel& label : computeListLabels(editor.document()))
        labels.push_back(label.text);
    CHECK(labels == std::vector<std::u16string>{u"1.", u"1.1.", u"1.1.1."});
    CHECK(textLookOf(editor.context()).list == ListKind::Multilevel);
    // It is another kind than a numbered one.
    REQUIRE(editor.run(startList(editor.context(), ListKind::Numbered)).ok());
    CHECK(textLookOf(editor.context()).list == ListKind::Numbered);
    select(editor, {{1}, 0}, {{3}, 1});
    CHECK_FALSE(textLookOf(editor.context()).list.has_value());
}

TEST_CASE("the look tells the kind of list if it is the same everywhere") {
    const auto listOf = [](std::u16string_view text) {
        const Marked marked = parse(text);
        Editor editor(marked.document);
        select(editor, marked.selection.anchor, marked.selection.head);
        return textLookOf(editor.context()).list;
    };
    CHECK(listOf(u"n1{^a}") == ListKind::Numbered);
    CHECK(listOf(u"n2{^a}") == ListKind::Bulleted);
    CHECK(listOf(u"n2{[a} n2l3{b]}") == ListKind::Bulleted);
    CHECK(listOf(u"L{^a}") == ListKind::Numbered);
    CHECK_FALSE(listOf(u"{^a}").has_value());
    CHECK_FALSE(listOf(u"n1{[a} n2{b]}").has_value());
    CHECK_FALSE(listOf(u"n1{[a} {b]}").has_value());
    CHECK_FALSE(listOf(u"{[a} n1{b]}").has_value());
}

TEST_CASE("text is underlined if all of it is, in whatever way") {
    Editor editor(parse(u"{[abc]}").document);
    select(editor, {{1}, 0}, {{1}, 3});
    const auto underline = [&editor](UnderlineStyle style) {
        REQUIRE(editor
                    .run(applyRunProps(editor.context(),
                                       RunPropsPatch().set(&RunProps::underline, Underline{style, {}})))
                    .ok());
    };
    underline(UnderlineStyle::Single);
    select(editor, {{1}, 1}, {{1}, 2});
    underline(UnderlineStyle::Double);
    select(editor, {{1}, 0}, {{1}, 3});
    CHECK(textLookOf(editor.context()).isUnderlined);
    CHECK_FALSE(textLookOf(editor.context()).text.underline.has_value());
    select(editor, {{1}, 1}, {{1}, 2});
    underline(UnderlineStyle::None);
    select(editor, {{1}, 0}, {{1}, 3});
    CHECK_FALSE(textLookOf(editor.context()).isUnderlined);
}

TEST_CASE("reading the look of a long selection can be given up") {
    std::vector<Block> all;
    for (std::uint64_t i = 0; i < 100; ++i) {
        Paragraph each = p({r(u"a"), r(u"b", bold())});
        each.id = {i + 1};
        all.push_back(block(std::move(each)));
    }
    Editor editor(withBody(styled(), BlockList(all)));
    select(editor, {{1}, 0}, {{100}, 2});
    int asked = 0;
    CHECK_FALSE(textLookOf(editor.context(), [&asked] { return ++asked < 10; }).has_value());
    CHECK(asked == 10);
    const std::optional<TextLook> look = textLookOf(editor.context(), [] { return true; });
    CHECK((look && look->text == textLookOf(editor.context()).text));
}

} // namespace de::test::format_copy
