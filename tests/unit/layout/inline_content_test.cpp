#include "layout/inline_content.h"

#include "support/fields.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using enum RevisionView;
using Kind = InlineItem::Kind;

// The first paragraph of a document, as it is shown.
InlineContent shown(const Document& document, const DerivedData& derived, RevisionView view = AllMarkup) {
    StyleResolver resolver;
    return inlineContent(document, get<Paragraph>(body(document), 0), derived, view, resolver);
}
InlineContent shown(const Document& document, RevisionView view = AllMarkup) {
    return shown(document, computeDerivedData(document), view);
}
InlineContent shown(const std::vector<Piece>& pieces, RevisionView view = AllMarkup) {
    return shown(doc(p(pieces)), view);
}

// Where each span ends.
std::vector<std::uint32_t> ends(const InlineContent& content) {
    std::vector<std::uint32_t> result;
    std::uint32_t at = 0;
    REQUIRE(content.looks.size() == content.spans.size());
    for (const StyledSpan& span : content.spans) {
        CHECK(span.begin == at);
        CHECK(span.end > span.begin);
        at = span.end;
        result.push_back(at);
    }
    CHECK(at == content.text.size());
    return result;
}
using Ends = std::vector<std::uint32_t>;

Piece marked(Piece piece, RevisionMarks marks) {
    piece.run.marks = ref(std::move(marks));
    return piece;
}
Piece inserted(Piece piece, std::u16string author = u"Ann") {
    return marked(std::move(piece), {ChangeMark{ref(RevisionInfo{std::move(author), "2026"}), {}}, {}, {}});
}
std::u16string author(const std::optional<ChangeMark>& mark) {
    return mark ? mark->info->author : std::u16string();
}
RunProps hidden() { return only(&RunProps::hidden, true); }
RunProps red() { return only(&RunProps::color, Color{false, 0xFF0000}); }

OpaqueInline marker(MarkerRole role) { return {emptyOf<OpaqueXml>(), role, {1}}; }

Field saved(FieldKind kind, const std::vector<Piece>& result) {
    Field field;
    field.spec.kind = kind;
    field.cached = slice(result);
    return field;
}

} // namespace

// ---- Spans -----------------------------------------------------------------------------------------------

TEST_CASE("an empty paragraph has no text and no spans") {
    const InlineContent content = shown(std::vector<Piece>{});
    CHECK(content.text.empty());
    CHECK(ends(content).empty());
}

TEST_CASE("a span has the font of the resolved run, and the look all of its properties") {
    RunProps props = bold();
    props.fontAscii = u"Noto Serif";
    props.size = fromPoints(18);
    props.italic = true;
    props.letterSpacing = 1000;
    props.language = "de-DE";
    props.color = Color{false, 0xFF0000};
    const InlineContent content = shown({r(u"plain "), r(u"styled", props)});
    CHECK(content.text == u"plain styled");
    REQUIRE(ends(content) == Ends{6, 12});
    CHECK(content.spans[0].font == FontRequest{u"Times New Roman", fromPoints(10), 400, false, 100, false});
    CHECK(content.spans[1].font == FontRequest{u"Noto Serif", fromPoints(18), 700, true, 100, false});
    CHECK(content.spans[1].letterSpacing == 1000);
    CHECK(content.spans[1].language == "de-DE");
    CHECK(content.looks[1].props->color == Color{false, 0xFF0000});
    CHECK(content.looks[1].props->hidden == false); // resolved
    CHECK_FALSE(content.looks[1].marks);
}

TEST_CASE("the styles of the document, the paragraph and the table count") {
    Document document = builtIn(styled("Heading1", p(u"title")));
    StyleResolver resolver;
    const Paragraph& paragraph = get<Paragraph>(body(document), 0);
    const Ref<RunProps> expected = resolver.run(document, paragraph.props, emptyOf<RunProps>());
    const InlineContent content = shown(document);
    REQUIRE(content.looks.size() == 1);
    CHECK(*content.looks[0].props == *expected);
    CHECK(content.spans[0].font.size == expected->size);
    CHECK(content.spans[0].font.size != fromPoints(10));

    StyleSheet sheet = *document.styles;
    Style style;
    style.id = "Red";
    style.kind = StyleKind::Table;
    style.run = ref(red());
    sheet.styles.push_back(ref(style));
    document.styles = ref(sheet);
    TablePlace place;
    place.table = ref(only(&TableProps::style, "Red"));
    CHECK(inlineContent(document, paragraph, {}, AllMarkup, resolver, place).looks[0].props->color ==
          Color{false, 0xFF0000});
}

TEST_CASE("neighbours that come out equal are one span, others are not") {
    Piece linked = r(u"b");
    linked.run.link = ref(Link{u"https://example.org", {}, {}});
    CHECK(ends(shown({r(u"a"), linked, r(u"c", only(&RunProps::bold, false))})) == Ends{3});
    CHECK(ends(shown({r(u"a"), r(u"b", red()), r(u"c")})) == Ends{1, 2, 3});
    // Marks by the same author, of different objects, and by another one.
    CHECK(ends(shown({inserted(r(u"a")), inserted(r(u"b", only(&RunProps::bold, false)))})) == Ends{2});
    CHECK(ends(shown({inserted(r(u"a")), inserted(r(u"b"), u"Bo")})) == Ends{1, 2});
}

TEST_CASE("each script gets its own font, and marks and joiners that of the text before them") {
    RunProps props;
    props.fontAscii = u"A";
    props.fontHighAnsi = u"H";
    props.fontEastAsia = u"E";
    props.fontComplex = u"C";
    props.size = fromPoints(10);
    props.sizeComplex = fromPoints(12);
    props.bold = true;
    props.italicComplex = true;
    props.language = "en";
    props.languageEastAsia = "ja";
    props.languageComplex = "he";
    const auto fonts = [&props](const std::u16string& text) {
        std::u16string result; // one letter for each unit
        const InlineContent content = shown({r(text, props)});
        ends(content);
        for (const StyledSpan& span : content.spans)
            result += std::u16string(span.end - span.begin, span.font.family[0]);
        return result;
    };
    CHECK(fonts(u"a1\u00E9\u0416") == u"AAHH");
    CHECK(fonts(u"\u05E9\u05B0 \u0645\u0E01\u0905") == u"CCACCC");
    CHECK(fonts(u"\u6F22\u30AB\uAC00\U00020000a") == u"EEEEEA");
    CHECK(fonts(u"e\u0301\u200D\u05E9\u0301\u6F22\uFE00\U000E0100") == u"AAACCEEEE");
    CHECK(fonts(u"\u0301a") == u"AA");
    CHECK(fonts(u"\U0001F469\u200D\U0001F467") == u"HHHHH");
    CHECK(fonts(u"\u6F22\t\u0301") == u"EAA");

    RunProps sign = props;
    sign.symbolFont = u"S";
    for (const auto* text : {u"\uF0FC", u"\u6F22", u"a"})
        CHECK(shown({r(text, sign)}).spans.at(0).font.family == u"S");

    const InlineContent content = shown({r(u"\u6F22\u05E9", props)});
    REQUIRE(ends(content) == Ends{1, 2});
    CHECK(content.spans[0].font == FontRequest{u"E", fromPoints(10), 700, false, 100, false});
    CHECK(content.spans[0].language == "ja");
    CHECK(content.spans[1].font == FontRequest{u"C", fromPoints(12), 400, true, 100, false});
    CHECK(content.spans[1].language == "he");

    props.rightToLeft = true;
    CHECK(fonts(u"a1\u6F22") == u"CCC");
}

TEST_CASE("text in one font but another language is a span of its own") {
    RunProps props;
    props.fontAscii = props.fontEastAsia = u"Same";
    props.language = "en";
    props.languageEastAsia = "ja";
    const InlineContent content = shown({r(u"a\u6F22", props)});
    REQUIRE(ends(content) == Ends{1, 2});
    CHECK(content.spans[0].font == content.spans[1].font);
    CHECK(content.spans[1].language == "ja");
    props.languageEastAsia = "en";
    CHECK(ends(shown({r(u"a\u6F22", props)})) == Ends{2});
}

TEST_CASE("a mark in a run of its own keeps the script of its letter") {
    RunProps props;
    props.fontAscii = u"A";
    props.fontComplex = u"C";
    RunProps other = props;
    other.color = Color{false, 1};
    const InlineContent content = shown({r(u"\u05E9", props), r(u"\u05B0", other)});
    REQUIRE(ends(content) == Ends{1, 2});
    CHECK(content.spans[1].font.family == u"C");
}

TEST_CASE("capitals are the text in upper case, and a letter that gets longer is one step") {
    const RunProps caps = only(&RunProps::caps, true);
    const InlineContent content = shown({r(u"a\u00DFb\t1 ", caps), r(u"x\u00DF")});
    CHECK(content.text == u"ASSB\t1 x\u00DF");
    CHECK(ends(content) == Ends{7, 9});
    CHECK(content.items.at(0).offset == 4);
    CHECK(content.map.toDisplay(1) == 1);
    CHECK(content.map.toDisplay(2) == 3);
    CHECK(content.map.toDisplay(6) == 7);
    CHECK(content.map.toModel(2, Side::Before) == 1); // between the two S
    CHECK(content.map.toModel(2, Side::After) == 2);
    CHECK(content.map.toModel(3) == 2);
    CHECK(content.map.toModel(8) == 7);
}

TEST_CASE("small capitals are smaller where the letter was no capital") {
    RunProps props = only(&RunProps::smallCaps, true);
    props.size = props.sizeComplex = fromPoints(10);
    const InlineContent content = shown({r(u"Ab\u00DF 1e\u0301.", props)});
    CHECK(content.text == u"ABSS 1E\u0301.");
    REQUIRE(ends(content) == Ends{1, 4, 6, 8, 9});
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(content.looks[i].isSmall == (i % 2 == 1));
        CHECK(content.spans[i].font.size == fromPoints(i % 2 == 1 ? 8 : 10));
    }
    props.caps = true; // goes before them
    const InlineContent all = shown({r(u"Ab", props)});
    CHECK(all.text == u"AB");
    CHECK(ends(all) == Ends{2});
    CHECK_FALSE(all.looks[0].isSmall);
}

TEST_CASE("the value of a field is in capitals too, and is still one unit") {
    Field number = saved(FieldKind::Page, {r(u"1", only(&RunProps::smallCaps, true))});
    const Document document = doc(p({r(u"a"), obj(number), r(u"b")}));
    DerivedData derived = computeDerivedData(document);
    derived.pageValues[{{1}, 1}] = {u"Xi\u00DF", false};
    const InlineContent content = shown(document, derived);
    CHECK(content.text == u"aXISSb");
    CHECK(content.fields.at(0) == InlineField{1, 1, 5, false, false});
    CHECK(content.map.toDisplay(2) == 5);
    CHECK(content.map.toModel(3) == 1);
}

TEST_CASE("the shaper is told how wide letters are, and whether they are kerned") {
    const auto fontOf = [](const RunProps& props) { return shown({r(u"a", props)}).spans.at(0).font; };
    CHECK(fontOf({}).stretch == 100);
    CHECK_FALSE(fontOf({}).kerning); // a document that names no limit has none, as in Word
    const auto scaled = [&](std::uint32_t percent) {
        return fontOf(only(&RunProps::scalePercent, percent)).stretch;
    };
    CHECK(scaled(33) == 33);
    CHECK(scaled(0) == 100); // makes no sense
    CHECK(scaled(4'000'000'000) == 600);

    RunProps props = only(&RunProps::size, fromPoints(12));
    props.kerningFrom = fromPoints(12);
    CHECK(fontOf(props).kerning);
    props.verticalPosition = VerticalPosition::Superscript; // the size of the run counts
    CHECK(fontOf(props).kerning);
    props.kerningFrom = fromPoints(12.5);
    CHECK_FALSE(fontOf(props).kerning);
}

TEST_CASE("superscript and subscript are two thirds as large") {
    RunProps props = only(&RunProps::size, fromPoints(12));
    props.verticalPosition = VerticalPosition::Superscript;
    CHECK(shown({r(u"2", props)}).spans[0].font.size == fromPoints(8));
    props.verticalPosition = VerticalPosition::Subscript;
    CHECK(shown({r(u"2", props)}).spans[0].font.size == fromPoints(8));
}

// ---- Hidden and deleted text -----------------------------------------------------------------------------

TEST_CASE("hidden text is left out in both views, also if a style hides it") {
    for (const RevisionView view : {AllMarkup, Final}) {
        const InlineContent content = shown({r(u"ab"), r(u"\tx\uFFFD", hidden()), r(u"cd")}, view);
        CHECK(content.text == u"abcd");
        CHECK(content.items.empty());
        CHECK(ends(content) == Ends{4});
        CHECK(content.map.toDisplay(5) == 2);
        CHECK(content.map.toDisplay(6) == 3);
        CHECK(content.map.toModel(2, Side::Before) == 2);
        CHECK(content.map.toModel(2, Side::After) == 5);
    }
    Document document = doc(p({r(u"a"), r(u"b", only(&RunProps::style, "Secret"))}));
    StyleSheet sheet;
    Style style;
    style.id = "Secret";
    style.kind = StyleKind::Character;
    style.run = ref(hidden());
    sheet.styles = {ref(style)};
    document.styles = ref(sheet);
    CHECK(shown(document).text == u"a");
}

TEST_CASE("deleted text is left out in the final view only, where nothing is marked") {
    const std::vector<Piece> pieces{r(u"a"), inserted(r(u"b")), deleted(r(u"c")), r(u"d")};
    const InlineContent all = shown(pieces);
    CHECK(all.text == u"abcd");
    REQUIRE(ends(all) == Ends{1, 2, 3, 4});
    REQUIRE(all.looks[1].marks);
    CHECK(all.looks[1].marks->inserted);
    REQUIRE(all.looks[2].marks);
    CHECK(all.looks[2].marks->deleted);

    const InlineContent result = shown(pieces, Final);
    CHECK(result.text == u"abd");
    REQUIRE(ends(result) == Ends{3});
    CHECK_FALSE(result.looks[0].marks);
    CHECK(result.map.toModel(2, Side::Before) == 2);
    CHECK(result.map.toModel(2, Side::After) == 3);
}

// ---- Objects ---------------------------------------------------------------------------------------------

TEST_CASE("tabs, breaks and objects stay as one character each, and say what they are") {
    const std::vector<Piece> pieces{r(u"a\tb\n"), obj(Break{}),      obj(Break{BreakKind::Column}),
                                    obj(Image{}), obj(NoteRef{{2}}), obj(OpaqueInline{}),
                                    r(u"c")};
    const Document document = doc(p(pieces), story(StoryKind::Footnote, p()));
    const InlineContent content = shown(document);
    CHECK(content.text == u"a\tb\n\uFFFC\uFFFC\uFFFC\uFFFC\uFFFCc");
    CHECK(ends(content) == Ends{10});
    const std::vector<std::pair<std::uint32_t, Kind>> expected{
        {1, Kind::Tab},   {3, Kind::LineBreak}, {4, Kind::PageBreak}, {5, Kind::ColumnBreak},
        {6, Kind::Image}, {7, Kind::Note},      {8, Kind::Opaque}};
    REQUIRE(content.items.size() == expected.size());
    const std::vector<InlineObject>& objects = get<Paragraph>(body(document), 0).objects;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        INFO("item " << i);
        CHECK(content.items[i].offset == expected[i].first);
        CHECK(content.items[i].kind == expected[i].second);
        const void* held =
            std::visit([](const auto& object) { return static_cast<const void*>(object.get()); },
                       content.items[i].object);
        const void* model =
            i < 2 ? nullptr
                  : std::visit([](const auto& object) { return static_cast<const void*>(object.get()); },
                               objects[i - 2]);
        CHECK(held == model);
    }
    for (std::uint32_t x = 0; x <= 10; ++x)
        CHECK(content.map.toDisplay(x) == x);
}

TEST_CASE("field markers have no character, and the text between them is ordinary") {
    const InlineContent content =
        shown({r(u"a"), obj(marker(MarkerRole::FieldBegin)), obj(marker(MarkerRole::FieldSeparate)), r(u"12"),
               obj(marker(MarkerRole::FieldEnd)), r(u"b")});
    CHECK(content.text == u"a12b");
    CHECK(content.items.empty());
    CHECK(content.fields.empty());
    CHECK(content.map.toDisplay(3) == 1);
    CHECK(content.map.toModel(1, Side::Before) == 1);
    CHECK(content.map.toModel(1, Side::After) == 3);
    CHECK(content.map.toModel(3, Side::Before) == 5);
    CHECK(content.map.toModel(3, Side::After) == 6);
}

// ---- Fields ----------------------------------------------------------------------------------------------

TEST_CASE("a field shows its value from the pages, then that from the text, then its saved result") {
    const Document document = doc(p({r(u"p "), field(FieldKind::Page, u"PAGE", {}, u"7"), r(u" "), seq()}));
    DerivedData derived = computeDerivedData(document);
    InlineContent content = shown(document, derived);
    CHECK(content.text == u"p 7 1"); // the caption number was 9 when it was saved
    REQUIRE(content.fields.size() == 2);
    CHECK(content.fields[0].model == 2);
    CHECK(content.fields[0].isSaved);
    CHECK(content.fields[1].model == 4);
    CHECK(content.fields[1].begin == 4);
    CHECK(content.fields[1].end == 5);
    CHECK_FALSE(content.fields[1].isSaved);

    derived.pageValues[{BlockId{1}, 2}] = {u"123", false};
    derived.pageValues[{BlockId{1}, 4}] = {u"", false};
    content = shown(document, derived);
    CHECK(content.text == u"p 123 ");
    CHECK_FALSE(content.fields[0].isSaved);
    CHECK(content.fields[0].begin == 2);
    CHECK(content.fields[0].end == 5);
    CHECK(content.map.toDisplay(2) == 2);
    CHECK(content.map.toDisplay(3) == 5);
    CHECK(content.map.toModel(3, Side::Before) == 2);
    CHECK(content.map.toModel(3, Side::After) == 3);
    CHECK(content.map.toModel(6, Side::Before) == 4); // around the empty one
    CHECK(content.map.toModel(6, Side::After) == 5);
}

TEST_CASE("a value has the look of the first shown run of the saved result, or else that of the field") {
    const Piece strong =
        obj(saved(FieldKind::Page, {r(u"x", hidden()), deleted(r(u"y")), r(u"1", red()), r(u"2", bold())}));
    Piece bare = obj(saved(FieldKind::Page, {}));
    bare.run.props = ref(bold());
    const Document document = doc(p({strong, inserted(bare)}));
    DerivedData derived;
    derived.pageValues[{BlockId{1}, 0}] = {u"33", false};
    derived.pageValues[{BlockId{1}, 1}] = {u"44", false};
    const InlineContent content = shown(document, derived);
    CHECK(content.text == u"3344");
    REQUIRE(ends(content) == Ends{2, 4});
    CHECK(content.looks[0].props->color == Color{false, 0xFF0000});
    CHECK(content.spans[0].font.weight == 400);
    CHECK_FALSE(content.looks[0].marks);
    CHECK(content.spans[1].font.weight == 700);
    CHECK(content.looks[1].marks);
}

TEST_CASE("tabs and line breaks in a value are items too") {
    const Document document = doc(p({field(FieldKind::Page, u"PAGE", {}, u"7")}));
    DerivedData derived;
    derived.pageValues[{BlockId{1}, 0}] = {u"a\nb\t", false};
    const InlineContent content = shown(document, derived);
    REQUIRE(content.items.size() == 2);
    CHECK(content.items[0].offset == 1);
    CHECK(content.items[0].kind == Kind::LineBreak);
    CHECK(content.items[1].offset == 3);
    CHECK(content.items[1].kind == Kind::Tab);
}

TEST_CASE("a cross-reference to nothing shows its saved text and says so") {
    const InlineContent content = shown({refTo(u"gone"), r(u"saved")});
    CHECK(content.text == u"savedsaved");
    REQUIRE(ends(content) == Ends{5, 10});
    CHECK(content.looks[0].missingTarget);
    CHECK_FALSE(content.looks[1].missingTarget);
    CHECK(content.fields[0].missingTarget);
}

TEST_CASE("a cross-reference to nothing keeps the looks and objects of its saved result") {
    Field field =
        saved(FieldKind::Ref, {r(u"a", bold()), r(u"SECRET", hidden()), obj(Image{}), deleted(r(u"d"))});
    field.spec.target = u"gone";
    const Document document = doc(p({obj(field)}));
    const InlineContent all = shown(document);
    CHECK(all.text == u"a\uFFFCd");
    REQUIRE(ends(all) == Ends{1, 2, 3});
    CHECK(all.spans[0].font.weight == 700);
    CHECK(all.looks[2].marks);
    for (const SpanLook& look : all.looks)
        CHECK(look.missingTarget);
    REQUIRE(all.items.size() == 1);
    CHECK(all.items[0].kind == Kind::Image);
    CHECK(shown(document, Final).text == u"a\uFFFC");
}

TEST_CASE("a cross-reference to nothing is never blank") {
    const auto missing = [](const std::vector<Piece>& result) {
        Field field = saved(FieldKind::Ref, result);
        field.spec.target = u"gone";
        return doc(p({r(u"<"), obj(field), r(u">")}));
    };
    for (const Document& document : {missing({}), missing({r(u"SECRET", hidden())})}) {
        const InlineContent content = shown(document);
        CHECK(content.text == u"<Missing reference>");
        REQUIRE(ends(content) == Ends{1, 18, 19});
        CHECK(content.looks[1].missingTarget);
        CHECK(content.fields.at(0).begin == 1);
        CHECK(content.fields.at(0).end == 18);
        CHECK(content.map.toModel(5) == 1);
    }
    const Document old = missing({deleted(r(u"old"))});
    CHECK(shown(old).text == u"<old>");
    CHECK(shown(old, Final).text == u"<Missing reference>");

    // Core gives no value to a reference in a deleted row.
    Row gone = row(cell(missing({}).stories->body()->blocks.front()));
    gone.marks = deleted(r(u"x")).run.marks;
    const Document inRow = doc(table(gone), p());
    StyleResolver resolver;
    const InlineContent content =
        inlineContent(inRow, *paragraphsOf(inRow).at({1}), computeDerivedData(inRow), AllMarkup, resolver);
    CHECK(content.text == u"<Missing reference>");
    CHECK(content.looks[1].missingTarget);

    // Other fields may well be blank.
    const Document page = doc(p({obj(saved(FieldKind::Page, {}))}));
    CHECK(shown(page).text.empty());
    DerivedData derived;
    derived.pageValues[{BlockId{1}, 0}] = {u"", false};
    CHECK(shown(page, derived).text.empty());
}

TEST_CASE("a cross-reference to hidden text says that it is missing and not what was saved") {
    const Document document = doc(p({refTo(u"a")}), p({r(u"SECRET", hidden())}));
    const InlineContent content = shown(withBookmark(document, u"a", 2));
    CHECK(content.text == u"Missing reference");
    CHECK(content.looks.at(0).missingTarget);
    CHECK(content.fields.at(0).missingTarget);
    CHECK_FALSE(content.fields.at(0).isSaved);
}

TEST_CASE("a saved result keeps its looks and objects, and loses its hidden text and markers") {
    const Field inner = saved(FieldKind::Seq, {r(u"in", red())});
    const Document document =
        doc(p({r(u"<"),
               obj(saved(FieldKind::Unknown,
                         {r(u"a\t"), r(u"b", bold()), r(u"no", hidden()), obj(marker(MarkerRole::FieldBegin)),
                          obj(inner), obj(Image{}), deleted(r(u"d"))})),
               r(u">")}));
    const InlineContent all = shown(document);
    CHECK(all.text == u"<a\tbin\uFFFCd>");
    CHECK(ends(all) == Ends{3, 4, 6, 7, 8, 9});
    CHECK(all.looks[2].props->color == Color{false, 0xFF0000});
    CHECK(all.looks[4].marks);
    REQUIRE(all.items.size() == 2);
    CHECK(all.items[0].offset == 2);
    CHECK(all.items[1].offset == 6);
    CHECK(all.items[1].kind == Kind::Image);
    REQUIRE(all.fields.size() == 1); // only that of the paragraph
    CHECK(all.fields[0].begin == 1);
    CHECK(all.fields[0].end == 8);
    CHECK(all.map.toModel(4, Side::Before) == 1);
    CHECK(all.map.toModel(4, Side::After) == 2);
    CHECK(shown(document, Final).text == u"<a\tbin\uFFFC>");
}

TEST_CASE("the tracked changes of a field go before those in its saved result") {
    const Field changed = saved(FieldKind::Unknown, {r(u"a"), inserted(r(u"b"), u"Bo"), deleted(r(u"c"))});
    const Document document = doc(p({inserted(obj(changed), u"Cy")}));
    const InlineContent content = shown(document);
    REQUIRE(ends(content) == Ends{2, 3});
    CHECK(author(content.looks[0].marks->inserted) == u"Cy");
    CHECK_FALSE(content.looks[0].marks->deleted);
    CHECK(author(content.looks[1].marks->inserted) == u"Cy");
    CHECK(author(content.looks[1].marks->deleted) == u"Ann");
    CHECK(shown(document, Final).text == u"ab");
}

TEST_CASE("a tracked change of formatting in a saved result stays beside those of the field") {
    const auto change = [](std::u16string who) {
        return ref(PropsChange<RunProps>{ref(RevisionInfo{std::move(who), "2026"}), emptyOf<RunProps>()});
    };
    const Field changed = saved(FieldKind::Unknown, {marked(r(u"a"), {{}, {}, change(u"Ann")})});
    const InlineContent content =
        shown({inserted(obj(changed)), marked(obj(changed), {{}, {}, change(u"Bo")})});
    REQUIRE(ends(content) == Ends{1, 2});
    CHECK(content.looks[0].marks->inserted);
    REQUIRE(content.looks[0].marks->formatted);
    CHECK(content.looks[0].marks->formatted->info->author == u"Ann");
    CHECK(content.looks[1].marks->formatted->info->author == u"Bo");
}

TEST_CASE("a hidden or deleted field shows nothing") {
    Piece secret = seq();
    secret.run.props = ref(hidden());
    const Document document = doc(p({secret, deleted(field(FieldKind::Unknown, u"X", {}, u"old"))}));
    CHECK(shown(document).text == u"old");
    CHECK(shown(document).fields.size() == 1);
    CHECK(shown(document, Final).text.empty());
    CHECK(shown(document, Final).fields.empty());
}

TEST_CASE("the objects behind a hidden one are still their own") {
    Piece secret = obj(Image{});
    secret.run.props = ref(hidden());
    const InlineContent content =
        shown({secret, obj(Break{}), deleted(obj(Image{})), obj(OpaqueInline{})}, Final);
    REQUIRE(content.items.size() == 2);
    CHECK(content.items[0].kind == Kind::PageBreak);
    CHECK(content.items[1].kind == Kind::Opaque);
}

TEST_CASE("labels are no part of the text") {
    Document document = doc(p(u"item"));
    DerivedData derived;
    derived.labels =
        std::make_shared<const DerivedData::Labels>(DerivedData::Labels{{BlockId{1}, {{1}, {1}, 0, u"1."}}});
    CHECK(shown(document, derived).text == u"item");
}

// ---- Hostile content -------------------------------------------------------------------------------------

TEST_CASE("fields nested deeper than the limit show nothing") {
    Field field = saved(FieldKind::Unknown, {r(u"x")});
    for (int i = 0; i < 40; ++i)
        field = saved(FieldKind::Unknown, {r(u"("), obj(field), r(u")")});
    // The result of the outermost one, and of 32 in it.
    CHECK(shown({obj(field)}).text == std::u16string(33, u'(') + std::u16string(33, u')'));
}

TEST_CASE("unpaired surrogates, control characters and graphemes cut by a run") {
    const std::u16string text = u"\xD83D"
                                u"a\xDC69\xDC69\x01\r\xD83D";
    const InlineContent content = shown({r(text), r(u"\xDC69\u0301", bold())});
    CHECK(content.text == text + u"\xDC69\u0301");
    CHECK(ends(content) == Ends{7, 9});
}

TEST_CASE("a value of a million characters") {
    const Document document = doc(p({r(u"a"), field(FieldKind::Page, u"PAGE", {}, u"7"), r(u"b")}));
    DerivedData derived;
    derived.pageValues[{BlockId{1}, 1}] = {std::u16string(1'000'000, u'x'), false};
    const InlineContent content = shown(document, derived);
    CHECK(content.text.size() == 1'000'002);
    CHECK(content.map.toModel(500'000, Side::After) == 2);
    CHECK(content.map.toModel(1'000'001) == 2);
}

// The timeout of the tests catches what is quadratic.
TEST_CASE("a paragraph with very many runs, fields and objects") {
    Paragraph paragraph;
    const auto field = ref(saved(FieldKind::Unknown, {r(u"saved"), r(u"!", bold())}));
    const auto image = ref(Image{});
    const Ref<RunProps> looks[] = {emptyOf<RunProps>(), ref(bold()), ref(hidden())};
    constexpr std::uint32_t count = 60'000;
    for (std::uint32_t i = 0; i < count; ++i) {
        paragraph.text += u"a\uFFFC\uFFFC";
        paragraph.objects.emplace_back(field);
        paragraph.objects.emplace_back(image);
        Run run;
        run.end = 3 * i + 3;
        run.props = looks[i % 3];
        paragraph.runs.push_back(run);
    }
    const InlineContent content = shown(doc(paragraph));
    CHECK(content.text.size() == count / 3 * 2 * 8);
    CHECK(content.fields.size() == count / 3 * 2);
    CHECK(content.map.toModel(content.map.toDisplay(3 * count)) == 3 * count - 3);
}
