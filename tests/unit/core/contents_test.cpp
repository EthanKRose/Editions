#include "core/commands/fields.h"
#include "core/commands/text.h"
#include "core/derived/outline.h"
#include "core/model/validate.h"
#include "core/style/style_index.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// "Update contents" (SPEC 4.6).
namespace de::test::contents_lists {

namespace {

Paragraph heading(int level, Paragraph paragraph) {
    return styled("Heading" + std::to_string(level), std::move(paragraph));
}
FieldBlock listOf(std::u16string instruction, const BlockList& children) {
    FieldBlock result = contents();
    result.field = ref(FieldSpec{FieldKind::Toc, std::move(instruction), {}, false});
    result.children = children;
    return result;
}
FieldBlock listOf(std::u16string instruction) { return listOf(std::move(instruction), blocks(p(u"old"))); }

const FieldBlock& listIn(const Document& document) {
    const FieldBlock* result = nullptr;
    eachNode(body(document), [&result]([[maybe_unused]] const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<FieldBlock>&>)
            result = result ? result : node.get();
    });
    REQUIRE(result);
    return *result;
}

// Names of new bookmarks are numbered from the time of day; at this one, the first is 1.
std::chrono::steady_clock::time_point steady() { return {}; }
std::chrono::system_clock::time_point epoch() { return {}; }

// Each entry as "style:text", with the bookmark of a page number in its place, and `!` before a link.
std::vector<std::u16string> entriesOf(const Document& document) {
    std::vector<std::u16string> result;
    for (const Block& block : listIn(document).children) {
        const Paragraph& entry = *std::get<Ref<Paragraph>>(block);
        std::u16string line;
        for (const char each : entry.props->style.value_or("-"))
            line += static_cast<char16_t>(static_cast<unsigned char>(each));
        line += u':';
        if (std::ranges::any_of(entry.runs, [](const Run& run) { return run.link != nullptr; }))
            line += u'!';
        std::size_t object = 0;
        for (const char16_t unit : entry.text)
            line += unit == objectCharacter ? std::get<Ref<Field>>(entry.objects.at(object++))->spec.target
                                            : std::u16string(1, unit);
        result.push_back(std::move(line));
    }
    return result;
}
using Entries = std::vector<std::u16string>;

// Updates the only list as one step that can be undone, and that changes nothing else but anchors and styles.
void update(Editor& editor) {
    const Document before = editor.document();
    const Result<Transaction> result = updateContents(editor.context(), listIn(before).id);
    REQUIRE(result);
    REQUIRE(editor.run(result.value()).ok());
    const Document after = editor.document();
    CHECK(validate(after).empty());
    const auto withoutList = [](const Document& document) {
        return withLists(body(document), {}, [](BlockList list, BlockId /*parent*/) {
            for (std::size_t i = 0; i < list.size(); ++i)
                if (std::holds_alternative<Ref<FieldBlock>>(list.at(i)))
                    list = list.replace(i, ref(contents()));
            return list;
        });
    };
    CHECK(withoutList(before) == withoutList(after));
    CHECK(listIn(before).field == listIn(after).field);
    if (result.value().steps.empty())
        return;
    CHECK(editor.undoLabel() == UndoLabel::UpdateContents);
    REQUIRE(editor.undo());
    CHECK(editor.document() == before);
    REQUIRE(editor.redo());
    CHECK(editor.document() == after);
}
Entries updated(const Document& document) {
    Editor editor(document, steady, epoch);
    update(editor);
    return entriesOf(editor.document());
}

// The hidden bookmark with this number.
std::u16string mark(char16_t number) { return u"_Toc00000000" + std::u16string(1, number); }

} // namespace

TEST_CASE("updating contents writes an entry for each heading", "[contents]") {
    const Document document = builtIn(
        p(u"before"), listOf(u" TOC \\o \"1-3\" \\h \\z \\u ", blocks(p(u"old"), table(row(cell(p()))), p())),
        heading(1, p({r(u"One\n"), deleted(r(u"gone")), r(u"two")})), p(u"text"),
        table(row(cell(heading(3, p(u"Cell"))))), wrapper(heading(2, p(u"Control"))), heading(4, p(u"Deep")),
        heading(1, p()));
    Editor editor(document, steady, epoch);
    update(editor);
    CHECK(entriesOf(editor.document()) == Entries{u"TOC1:!One two\t" + mark(u'1'),
                                                  u"TOC3:!Cell\t" + mark(u'2'),
                                                  u"TOC2:!Control\t" + mark(u'3')});
    // The bookmark is over the whole heading, and a number as well as a link leads to it.
    const AnchorRecord made = editor.document().anchors->at(0);
    CHECK(made.payload->name == mark(u'1'));
    CHECK(made.anchor.start == Position{{9}, 0});
    CHECK(made.anchor.end == Position{{9}, 11});
    const Paragraph& entry = get<Paragraph>(listIn(editor.document()).children, 0);
    CHECK(entry.runs.size() == 1);
    CHECK(entry.runs.front().link->anchor == mark(u'1'));
    const Field& page = *std::get<Ref<Field>>(entry.objects.front());
    CHECK(page.spec == FieldSpec{FieldKind::PageRef, u" PAGEREF _Toc000000001 \\h ", mark(u'1'), false});
    CHECK(page.cached.text.empty());
}

TEST_CASE("updating contents again changes nothing, and keeps bookmarks and page numbers", "[contents]") {
    Document document = builtIn(
        listOf(u"TOC \\h",
               blocks(p({r(u"One\t"), field(FieldKind::PageRef, u"PAGEREF _Toc5 \\h", u"_Toc5", u"17")}),
                      p(u"Two"))),
        heading(1, p(u"One")), heading(2, p(u"Two")), heading(2, p(u"Three")));
    document = withBookmark(document, u"other", 4);
    document = withBookmark(document, u"_Toc5", 4);
    document = withBookmark(document, u"_toc000000001", {{5}, 0}, {{5}, 0}); // empty, but the name is taken
    document = withBookmark(document, u"_Toc000000003", 6);
    Editor editor(document, steady, epoch);
    update(editor);
    CHECK(entriesOf(editor.document()) ==
          Entries{u"TOC1:!One\t_Toc5", u"TOC2:!Two\t" + mark(u'2'), u"TOC2:!Three\t" + mark(u'3')});
    const Paragraph& entry = get<Paragraph>(listIn(editor.document()).children, 0);
    CHECK(std::get<Ref<Field>>(entry.objects.front())->cached.text == u"17");
    CHECK(editor.document().anchors->size() == 5);
    CHECK(updateContents(editor.context(), listIn(editor.document()).id).value().steps.empty());

    // Edits in the list last until the next update.
    REQUIRE(editor.setSelection({{entry.id, 1}, {entry.id, 1}}).ok());
    const Document clean = editor.document();
    REQUIRE(editor.run(insertText(editor.context(), u"x")).ok());
    update(editor);
    CHECK(equalIgnoringBlockIds(editor.document(), clean));
    CHECK(editor.selection().head.block == blockId(listIn(editor.document()).children.front()));
}

TEST_CASE("which paragraphs a contents list takes, and how", "[contents]") {
    Paragraph direct = p(u"direct");
    direct.props = ref(only(&ParagraphProps::outlineLevel, 1U));
    const auto with = [&](const std::u16string& instruction) {
        return updated(builtIn(heading(1, p(u"one")), heading(2, p(u"two")), heading(5, p(u"five")), direct,
                               styled("Caption", p(u"caption")), styled("Title", p(u"title")),
                               listOf(instruction)));
    };
    const std::u16string a = mark(u'1');
    const std::u16string b = mark(u'2');
    const std::u16string c = mark(u'3');
    CHECK(with(u"TOC") ==
          Entries{u"TOC1:one\t" + a, u"TOC2:two\t" + b, u"TOC5:five\t" + c, u"TOC2:direct\t_Toc000000004"});
    CHECK(with(u"TOC \\o") == Entries{u"TOC1:one\t" + a, u"TOC2:two\t" + b, u"TOC5:five\t" + c});
    CHECK(with(u"TOC \\o 2-5 \\n") == Entries{u"TOC2:two", u"TOC5:five"});
    CHECK(with(u"TOC \\o \"1-2\" \\n 2-9") == Entries{u"TOC1:one\t" + a, u"TOC2:two"});
    CHECK(with(u"TOC \\o \"1-2\" \\n \\h") == Entries{u"TOC1:!one", u"TOC2:!two"});
    CHECK(with(u"TOC \\u") ==
          Entries{u"TOC1:one\t" + a, u"TOC2:two\t" + b, u"TOC5:five\t" + c, u"TOC2:direct\t_Toc000000004"});
    CHECK(with(u"TOC \\u \\o 1-1") == Entries{u"TOC1:one\t" + a});
    CHECK(with(u"TOC \\t \"CAPTION,3, Title ,1,heading 2,0,None,2\"") ==
          Entries{u"TOC3:caption\t" + a, u"TOC1:title\t" + b});
    CHECK(with(u"TOC \\o 1-1 \\t \"caption;2;title\"") ==
          Entries{u"TOC1:one\t" + a, u"TOC2:caption\t" + b, u"TOC1:title\t" + c});
}

TEST_CASE("a contents list without headings says so", "[contents]") {
    const Entries expected{u"-:There are no headings to list yet."};
    CHECK(updated(builtIn(listOf(u"TOC"), p(u"text"))) == expected);
    CHECK(updated(builtIn(listOf(u"TOC", blocks(heading(1, p(u"in it")))), p())) == expected);
}

TEST_CASE("a contents list keeps the section break at its end", "[contents]") {
    const Ref<SectionProps> section = ref(only(&SectionProps::pageWidth, fromPoints(300)));
    Paragraph last = p(u"old");
    last.mark.sectionBreak = section;
    for (const bool hasHeadings : {true, false}) {
        const Document document =
            builtIn(wrapper(listOf(u"TOC", blocks(p(u"x"), wrapper(last)))),
                    heading(hasHeadings ? 1 : 0, p(u"a")), heading(hasHeadings ? 2 : 0, p(u"b")));
        Editor editor(document, steady, epoch);
        update(editor);
        const BlockList& children = listIn(editor.document()).children;
        CHECK(children.size() == (hasHeadings ? 2 : 1));
        CHECK(std::get<Ref<Paragraph>>(children.back())->mark.sectionBreak == section);
        if (hasHeadings)
            CHECK(!std::get<Ref<Paragraph>>(children.front())->mark.sectionBreak);
    }
}

TEST_CASE("missing entry styles are made", "[contents]") {
    Document document = builtIn(heading(5, p(u"five")), heading(1, p(u"one")), listOf(u"TOC"));
    StyleSheet sheet = *document.styles;
    std::erase_if(sheet.styles, [](const Ref<Style>& style) { return style->id.starts_with("TOC"); });
    Style other; // has the ID, but is another style
    other.id = "TOC5";
    other.name = u"Mine";
    sheet.styles.push_back(ref(other));
    Style own; // the entry style in a file of another language
    own.id = "Verzeichnis1";
    own.name = u"TOC 1";
    sheet.styles.push_back(ref(own));
    document.styles = ref(sheet);
    document.finalSection = ref(only(&SectionProps::pageWidth, fromPoints(400)));
    Editor editor(document, steady, epoch);
    update(editor);
    CHECK(entriesOf(editor.document()) ==
          Entries{u"TOC5a:five\t" + mark(u'1'), u"Verzeichnis1:one\t" + mark(u'2')});
    const Ref<Style> made = editor.document().styles->find("TOC5a");
    REQUIRE(made);
    CHECK(made->name == u"toc 5");
    CHECK(made->basedOn == "Normal");
    CHECK(made->paragraph->indentStart == fromPoints(44));
    const auto tabs = made->paragraph->tabs.value_or(std::vector<TabStop>());
    REQUIRE(tabs.size() == 1);
    CHECK(tabs.front().position == fromPoints(400) - 2 * fromPoints(72));
    CHECK(editor.document().styles->styles.size() == sheet.styles.size() + 1);
}

TEST_CASE("a new entry style is based on the default style, whatever its name", "[contents]") {
    Paragraph deepest = p(u"a");
    deepest.props = ref(only(&ParagraphProps::outlineLevel, 8U));
    Document document = doc(deepest, styled("Other", p(u"b")), listOf(u"TOC \\u \\t Special,9"));
    StyleSheet sheet;
    Style standard;
    standard.id = "Standard";
    standard.isDefault = true;
    sheet.styles.push_back(ref(standard));
    Style special;
    special.id = "Other";
    special.name = u"special";
    sheet.styles.push_back(ref(special));
    document.styles = ref(sheet);
    Editor editor(document, steady, epoch);
    update(editor);
    CHECK(entriesOf(editor.document()) == Entries{u"TOC9:a\t" + mark(u'1'), u"TOC9:b\t" + mark(u'2')});
    const Ref<Style> made = editor.document().styles->find("TOC9");
    REQUIRE(made);
    CHECK(made->basedOn == "Standard");
    CHECK(made->next == "Standard");
    CHECK(updateContents(editor.context(), listIn(editor.document()).id).value().steps.empty());
}

TEST_CASE("only a _Toc bookmark over a heading is used again", "[contents]") {
    Document document = builtIn(heading(1, p(u"one")), heading(1, p(u"two")), listOf(u"TOC"));
    document = withBookmark(document, u"_Ref1", 1);
    document = withBookmark(document, u"_Toc7", {{1}, 1}, {{2}, 1});
    document = withBookmark(document, u"_Toc8", {{2}, 1}, {{2}, 2});
    CHECK(updated(document) == Entries{u"TOC1:one\t" + mark(u'1'), u"TOC1:two\t_Toc8"});
}

TEST_CASE("a bookmark name that is still referred to is not given to another heading", "[contents]") {
    Editor editor(
        builtIn(listOf(u"TOC \\h"), listOf(u"TOC \\h"), heading(1, p(u"Alpha")), heading(1, p(u"Beta"))),
        steady, epoch);
    const auto lists = [&editor] {
        std::vector<BlockId> result;
        for (const Block& block : body(editor.document()))
            if (std::holds_alternative<Ref<FieldBlock>>(block))
                result.push_back(blockId(block));
        return result;
    };
    for (const BlockId list : lists())
        REQUIRE(editor.run(updateContents(editor.context(), list).value()).ok());
    const Entries before = entriesOf(editor.document());
    REQUIRE(before == Entries{u"TOC1:!Alpha\t" + mark(u'1'), u"TOC1:!Beta\t" + mark(u'2')});
    // The text of Alpha goes with its bookmark, and another heading comes in its place.
    REQUIRE(editor.setSelection({{{5}, 0}, {{5}, 5}}).ok());
    REQUIRE(editor.run(deleteSelection(editor.context(), DeleteUnit::GraphemeAfter)).ok());
    REQUIRE(editor.run(insertText(editor.context(), u"Gamma")).ok());
    REQUIRE(editor.run(updateContents(editor.context(), lists().back()).value()).ok());
    CHECK(entriesOf(editor.document()) == before); // whose Alpha has no target now
    const AnchorTable& anchors = *editor.document().anchors;
    REQUIRE(anchors.size() == 2);
    CHECK(anchors.payload(0)->name == mark(u'2'));
    CHECK(anchors.payload(1)->name == mark(u'3'));
}

TEST_CASE("a new bookmark name is one that nothing in the document uses", "[contents]") {
    const auto xml = [](std::string text) { return ref(OpaqueXml{std::move(text), {}, {}, {}, {}}); };
    Piece linked = r(u"link");
    linked.run.link = ref(Link{{}, mark(u'1'), {}, {}});
    Field outer;
    outer.cached = slice({field(FieldKind::PageRef, u"PAGEREF _TOC000000002", u"_TOC000000002", u"1")});
    const Document document =
        builtIn(listOf(u"TOC \\h"), heading(1, p(u"Alpha")), p({linked, obj(outer)}),
                p({deleted(refTo(mark(u'3'))),
                   field(FieldKind::Unknown, u"PAGE \\x \"" + mark(u'4') + u"\"", {}, u"1")}),
                table(row(cell(listOf(u"TOC \\b " + mark(u'5')), p()))),
                p({obj(OpaqueInline{
                    xml("<w:instrText> REF _Toc000000006 \\h</w:instrText>"), MarkerRole::None, {}})}),
                OpaqueBlock{{}, xml("<w:hyperlink w:anchor=\"_Toc000000007\"/>")}, p(),
                story(StoryKind::Header, p({refTo(mark(u'8'))})));
    CHECK(updated(document) == Entries{u"TOC1:!Alpha\t" + mark(u'9')});
}

TEST_CASE("the numbers of new bookmarks start from the time", "[contents]") {
    Editor editor(builtIn(listOf(u"TOC"), heading(1, p(u"Alpha"))), steady,
                  [] { return epoch() + std::chrono::milliseconds(7'123'456'788); });
    update(editor);
    CHECK(entriesOf(editor.document()) == Entries{u"TOC1:Alpha\t_Toc123456789"});
}

TEST_CASE("a field with one end in the list goes, and the selection stays", "[contents]") {
    const auto marker = [](MarkerRole role) { return obj(OpaqueInline{emptyOf<OpaqueXml>(), role, {1}}); };
    const Paragraph start = p({r(u"a"), marker(MarkerRole::FieldBegin), marker(MarkerRole::FieldSeparate)});
    Editor editor(builtIn(start, listOf(u"TOC", blocks(p({r(u"x"), marker(MarkerRole::FieldEnd)}))),
                          heading(1, p(u"b"))),
                  steady, epoch);
    const Selection selection{{{4}, 0}, {{4}, 1}};
    REQUIRE(editor.setSelection(selection).ok());
    REQUIRE(editor.run(updateContents(editor.context(), {2}).value()).ok());
    CHECK(paragraphsOf(editor.document()).at({1})->text == u"a");
    CHECK(entriesOf(editor.document()) == Entries{u"TOC1:b\t" + mark(u'1')});
    CHECK(editor.selection() == selection);
}

TEST_CASE("a heading shows the values of its fields in the list", "[contents]") {
    CHECK(updated(builtIn(listOf(u"TOC"), heading(1, p({r(u"Part "), seq({}, u"Part")})))) ==
          Entries{u"TOC1:Part 1\t" + mark(u'1')});
}

TEST_CASE("a contents list leaves out hidden text", "[contents]") {
    const RunProps hidden = only(&RunProps::hidden, true);
    CHECK(updated(builtIn(listOf(u"TOC"), heading(1, p({r(u"open"), r(u"SECRET", hidden)})),
                          heading(1, p({r(u"SECRET", hidden)})))) == Entries{u"TOC1:open\t" + mark(u'1')});
}

TEST_CASE("a contents list leaves out text hidden by the style of the table it is in", "[contents]") {
    const RunProps hidden = only(&RunProps::hidden, true), open = only(&RunProps::hidden, false);
    const auto inTable = [](auto block) {
        Table around = table(row(cell(std::move(block), p())));
        around.props = ref(only(&TableProps::style, "Dark"));
        return around;
    };
    Piece number = field(FieldKind::PageRef, u"PAGEREF _Toc5 \\h", u"_Toc5", {});
    Field saved = *std::get<Ref<Field>>(number.objects.front());
    saved.cached = slice({r(u"1", open), r(u"SECRET")});
    number.objects.front() = ref(saved);
    Document document = builtIn(inTable(listOf(u"TOC \\h", blocks(p({r(u"x\t"), number})))), // 1 to 6
                                inTable(heading(1, p({r(u"SECRET"), r(u"open", open)}))),
                                inTable(heading(1, p(u"SECRET"))), p());
    StyleSheet sheet = *document.styles;
    Style style;
    style.id = "Dark";
    style.kind = StyleKind::Table;
    style.run = ref(hidden);
    sheet.styles.push_back(ref(std::move(style)));
    document.styles = ref(std::move(sheet));
    Editor editor(withBookmark(document, u"_Toc5", 10), steady, epoch);
    update(editor);
    CHECK(entriesOf(editor.document()) == Entries{u"TOC1:!open\t_Toc5"});
    const Paragraph& entry = get<Paragraph>(listIn(editor.document()).children, 0);
    CHECK(std::get<Ref<Field>>(entry.objects.front())->cached.text == u"1");
}

TEST_CASE("a contents list that cannot be updated stays as it is", "[contents]") {
    for (const char16_t* instruction :
         {u"TOC \\c Figure", u"TOC \\f", u"TOC \\b part", u"TOC \\a Table", u"TOC \\l 1-3"}) {
        Editor editor(builtIn(listOf(instruction), heading(1, p(u"a"))), steady, epoch);
        CHECK(!updateContents(editor.context(), listIn(editor.document()).id));
    }
    FieldBlock locked = listOf(u"TOC");
    FieldSpec spec = *locked.field;
    spec.locked = true;
    locked.field = ref(spec);
    FieldBlock index = listOf(u"INDEX");
    spec = *index.field;
    spec.kind = FieldKind::Unknown;
    index.field = ref(spec);
    Editor editor(builtIn(locked, index, p(u"a")), steady, epoch);
    CHECK(!updateContents(editor.context(), {1}));
    CHECK(!updateContents(editor.context(), {3}));
    CHECK(!updateContents(editor.context(), {5}));  // a paragraph
    CHECK(!updateContents(editor.context(), {99})); // nothing
}

} // namespace de::test::contents_lists
