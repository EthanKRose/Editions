#include "core/derived/field_values.h"

#include "core/commands/text.h"
#include "core/derived/field_instruction.h"
#include "core/derived/number_text.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace de::test::field_values {

namespace {

// What each field of the document shows, story by story: its value, `?` and the saved text without a target,
// `-` without a value.
struct Shown {
    std::vector<std::u16string> all;

    Shown(std::initializer_list<std::u16string> texts) : all(texts) {}
    friend bool operator==(const Shown&, const Shown&) = default;
    friend std::ostream& operator<<(std::ostream& out, const Shown& shown) {
        for (const std::u16string& each : shown.all) {
            out << '|';
            for (const char16_t unit : each)
                out << (unit < 0x7F ? static_cast<char>(unit) : '#');
        }
        return out;
    }
};
Shown shownIn(const Document& document, const FieldValues& values) {
    Shown result{};
    for (const Ref<Story>& each : document.stories->all())
        eachNode(each->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
                std::size_t object = 0;
                for (std::uint32_t i = 0; i < node->text.size(); ++i) {
                    const FieldValue* value = values.find(node->id, i);
                    if (node->text[i] != objectCharacter ||
                        !std::holds_alternative<Ref<Field>>(node->objects[object++])) {
                        CHECK(!value);
                        continue;
                    }
                    result.all.push_back(!value ? u"-" : (value->missingTarget ? u"?" : u"") + value->text);
                }
            }
        });
    return result;
}
Shown shown(const Document& document) { return shownIn(document, computeFieldValues(document)); }

Paragraph item(std::uint32_t level, Paragraph paragraph, std::uint64_t list = 1) {
    ParagraphProps props = *paragraph.props;
    props.numbering = NumId{list};
    props.numberingLevel = level;
    paragraph.props = ref(std::move(props));
    return paragraph;
}

// Lists "1." "(a)" "i." in 1, "1." "1.1" "1.1.1." in 2, bullets in 3, and "1." "1.1" "no 2 1" in 4.
Document withLists(Document document) {
    Numbering result;
    const std::vector<std::vector<std::u16string>> texts{{u"%1.", u"(%2)", u"%3."},
                                                         {u"%1.", u"%1.%2", u"%1.%2.%3."},
                                                         {u"*", u"*", u"*"},
                                                         {u"%1.", u"%1.%2", u"no 2 %3"}};
    for (std::uint64_t id = 1; id <= texts.size(); ++id) {
        AbstractNumbering list;
        list.id = {id};
        for (std::uint32_t level = 0; level < 3; ++level) {
            NumberingLevel each;
            each.level = level;
            each.text = texts[id - 1][level];
            using enum NumberFormat;
            each.format = id == 3                 ? Bullet
                          : id != 1 || level == 0 ? Decimal
                          : level == 1            ? LowerLetter
                                                  : LowerRoman;
            list.levels.push_back(std::move(each));
        }
        result.abstracts.push_back(std::move(list));
        result.instances.push_back({{id}, {id}, {}});
    }
    document.numbering = ref(std::move(result));
    return document;
}

} // namespace

TEST_CASE("captions count in document order, wherever they are", "[fields]") {
    Row gone = row(cell(p({seq()})));
    gone.marks = deleted(r(u"x")).run.marks;
    const Document document =
        doc(p({seq(), r(u" and "), seq({}, u"Table")}), table(row(cell(p({seq()})), cell(p({seq()}))), gone),
            wrapper(p({deleted(seq()), seq({}, u"fIGURE")})), contents(p({seq()})),
            story(StoryKind::Footnote, p({seq(), seq()})));
    CHECK(shown(document) == Shown{u"1", u"1", u"2", u"3", u"-", u"-", u"4", u"5", u"1", u"2"});
}

TEST_CASE("the switches of a caption number", "[fields]") {
    const std::uint32_t most = std::numeric_limits<std::uint32_t>::max();
    const auto check = [](const std::vector<std::u16string>& switches, const Shown& expected) {
        std::vector<Piece> pieces(switches.size());
        std::ranges::transform(switches, pieces.begin(), [](const auto& each) { return seq(each); });
        CHECK(shown(doc(p(pieces))) == expected);
    };
    check({u"", u"\\c", u"\\n", u"\\N", u"\\C"}, {u"1", u"1", u"2", u"3", u"3"});
    check({u"\\c", u""}, {u"0", u"1"});
    check({u"\\r 7", u"", u"\\r7", u"\\r \"12\"", u"\\r 0", u""}, {u"7", u"8", u"7", u"12", u"0", u"1"});
    check({u"\\r 99999999999", u"", u"\\r"},
          {numberText(most, NumberFormat::Decimal), numberText(most, NumberFormat::Decimal),
           numberText(most, NumberFormat::Decimal)});
    check({u"\\r -3", u"\\r x", u"\\r 5 \\c"}, {u"1", u"2", u"5"});
    check({u"\\h", u"", u"\\h \\* roman"}, {u"", u"2", u"iii"});
    check({u"\\* ARABIC", u"\\* alphabetic", u"\\* ALPHABETIC", u"\\*roman", u"\\* \"Roman\"", u"\\* Ordinal",
           u"\\* CardText", u"\\* OrdText", u"\\* MERGEFORMAT", u"\\* CHARFORMAT \\* roman",
           u"\\* roman \\* Arabic"},
          {u"1", u"b", u"C", u"iv", u"V", u"6th", u"seven", u"eighth", u"9", u"x", u"11"});
    // They count, but what they show is not supported.
    check({u"\\* Upper", u"\\# 00", u"\\s 1", u"\\* roman \\* Lower", u"\\*", u""},
          {u"-", u"-", u"-", u"-", u"5", u"6"});
    check({u"bookmark", u""}, {u"-", u"1"}); // the number at another place
}

TEST_CASE("a locked caption number counts and keeps its saved text", "[fields]") {
    Field locked = *std::get<Ref<Field>>(seq().objects.front());
    locked.spec.locked = true;
    CHECK(shown(doc(p({seq(), obj(locked), seq()}))) == Shown{u"1", u"-", u"3"});
}

TEST_CASE("a caption number without a target takes the name from the instruction", "[fields]") {
    CHECK(shown(doc(p({field(FieldKind::Seq, u"SEQ \"My \\\"list\" \\* roman", {}, u"9"),
                       field(FieldKind::Seq, u"SEQ name", u"My \"list", u"9"),
                       field(FieldKind::Seq, u"SEQ", {}, u"9"), field(FieldKind::Seq, {}, {}, u"9")}))) ==
          Shown{u"i", u"2", u"-", u"-"});
}

TEST_CASE("only layout knows page numbers", "[fields]") {
    CHECK(shown(doc(p({field(FieldKind::Page, u"PAGE", {}, u"1"), field(FieldKind::NumPages, u"", {}, u"1"),
                       field(FieldKind::PageRef, u"PAGEREF x", u"x", u"1"),
                       field(FieldKind::Unknown, u"DATE", {}, u"1")}))) == Shown{u"-", u"-", u"-", u"-"});
}

TEST_CASE("a Ref shows the visible text of its bookmark", "[fields]") {
    Document document = doc(p({r(u"before "), r(u"old"), deleted(r(u"er")), r(u" text"), obj(Break{})}),
                            p(u"middle"), table(row(cell(p(u"cell")))), p(u"end"), // 2, 6 and 7
                            p({refTo(u"one"), refTo(u"more"), refTo(u"line"), refTo(u"ONE", u"\\h"),
                               refTo(u"one", u"\\* MERGEFORMAT"), refTo(u"one", u"\\* Upper"),
                               refTo(u"one", u"\\p"), refTo(u"none", u"\\p"), refTo(u"")}));
    document = withBookmark(document, u"one", {{1}, 7}, {{1}, 17});
    document = withBookmark(document, u"more", {{1}, 13}, {{7}, 2});
    document = withBookmark(document, u"line", {{2}, 0}, {{6}, 0});
    CHECK(shown(document) == Shown{u"old text", u"text\nmiddle\ncell\nen", u"middle", u"old text",
                                   u"old text", u"-", u"-", u"?saved", u"?saved"});
}

TEST_CASE("the exact name of a bookmark goes before one in another case", "[fields]") {
    Document document = doc(p(u"ab"), p({refTo(u"X"), refTo(u"x"), refTo(u"y")}));
    document = withBookmark(document, u"X", {{1}, 0}, {{1}, 1});
    document = withBookmark(document, u"x", {{1}, 1}, {{1}, 2});
    document = withBookmark(document, u"Y", {{1}, 1}, {{1}, 2});
    CHECK(shown(document) == Shown{u"a", u"b", u"b"});
}

TEST_CASE("a Ref to nothing visible has no target, but one to a picture keeps its saved text", "[fields]") {
    Document document = doc(p({deleted(r(u"gone")), r(u"x"), obj(Image{})}),
                            p({refTo(u"deleted"), refTo(u"empty"), refTo(u"picture"),
                               refTo(u"deleted", u"\\r"), refTo(u"empty", u"\\r")}));
    document = withBookmark(document, u"deleted", {{1}, 0}, {{1}, 4});
    document = withBookmark(document, u"empty", {{1}, 5}, {{1}, 5});
    document = withBookmark(document, u"picture", {{1}, 5}, {{1}, 6});
    CHECK(shown(document) == Shown{u"?saved", u"?saved", u"-", u"?saved", u"0"});
}

TEST_CASE("a Ref leaves out hidden text, also in saved results and if a style hides it", "[fields]") {
    const RunProps hidden = only(&RunProps::hidden, true);
    const auto valueOf = [](Document document) {
        document = withBookmark(document, u"a", 1);
        return shown(document);
    };
    CHECK(valueOf(builtIn(p({r(u"open "), r(u"SECRET", hidden)}), p({refTo(u"a")}))) == Shown{u"open "});

    // In the saved results of fields and of fields in them.
    const auto saved = [](const std::vector<Piece>& pieces) {
        Field field;
        field.cached = slice(pieces);
        return obj(std::move(field));
    };
    const Piece nested = saved({r(u"b"), r(u"SECRET", hidden), saved({r(u"SECRET", hidden), r(u"c")})});
    Piece hiddenField = saved({r(u"SECRET")});
    hiddenField.run.props = ref(hidden);
    CHECK(valueOf(builtIn(p({r(u"a"), nested, hiddenField, r(u"d")}), p({refTo(u"a")}))) ==
          Shown{u"-", u"-", u"abcd"});

    // By a character style, a paragraph style and a table style. Two styles that hide show the text (SPEC
    // 4.4), and so does the run that says so itself.
    const auto styledDocument = [&](Paragraph paragraph, bool isTableHidden = false) {
        Table around = table(row(cell(std::move(paragraph))));
        around.props = ref(only(&TableProps::style, "Table"));
        Document document = builtIn(around, p({refTo(u"a")}));
        StyleSheet sheet = *document.styles;
        for (const auto& [id, kind] : {std::pair{"Secret", StyleKind::Character},
                                       {"Dark", StyleKind::Paragraph},
                                       {"Table", StyleKind::Table}}) {
            Style style;
            style.id = id;
            style.kind = kind;
            if (kind != StyleKind::Table || isTableHidden)
                style.run = ref(hidden);
            sheet.styles.push_back(ref(std::move(style)));
        }
        document.styles = ref(std::move(sheet));
        return withBookmark(document, u"a", 4);
    };
    const RunProps secret = only(&RunProps::style, "Secret");
    const RunProps open = only(&RunProps::hidden, false);
    CHECK(shown(styledDocument(p({r(u"open "), r(u"SECRET", secret)}))) == Shown{u"open "});
    CHECK(shown(styledDocument(styled("Dark", p({r(u"SECRET"), r(u"both", secret), r(u"own", open)})))) ==
          Shown{u"bothown"});
    CHECK(shown(styledDocument(p({r(u"SECRET"), r(u"both", secret), r(u"own", open)}), true)) ==
          Shown{u"bothown"});
}

TEST_CASE(
    "a Ref to hidden text only does not show what was saved, and a hidden paragraph leaves no empty line",
    "[fields]") {
    const RunProps hidden = only(&RunProps::hidden, true);
    const Piece secret = r(u"SECRET", hidden);
    for (const auto& pieces : {std::vector{secret}, {deleted(secret)}, {secret, deleted(r(u"gone"))}}) {
        Document all = builtIn(p(pieces), p({r(u"see "), refTo(u"a")}), p({refTo(u"b"), refTo(u"a")}));
        all = withBookmark(all, u"a", 1);
        CHECK(shown(withBookmark(all, u"b", 2)) ==
              Shown{u"?Missing reference", u"see Missing reference", u"?Missing reference"});
    }

    Paragraph gone = p({r(u"SECRET", hidden)});
    gone.mark.props = ref(hidden);
    const Document document = builtIn(p(u"a"), gone, p(u"b"), p({refTo(u"a")}));
    CHECK(shown(withBookmark(document, u"a", {{1}, 0}, {{3}, 1})) == Shown{u"a\nb"});
}

TEST_CASE("the text of a Ref without a target leaves out hidden text", "[fields]") {
    Field field;
    field.spec = {FieldKind::Ref, u"REF gone", u"gone", false};
    field.cached = slice({r(u"open"), r(u"SECRET", only(&RunProps::hidden, true))});
    CHECK(shown(builtIn(p({obj(field)}))) == Shown{u"?open"});
}

TEST_CASE("what stands before deleted text is not in its bookmark", "[fields]") {
    const Document document = doc(p({r(u"x"), deleted(r(u"gone")), r(u"y")}), p({refTo(u"b")}));
    CHECK(shown(withBookmark(document, u"b", {{1}, 1}, {{1}, 5})) == Shown{u"?saved"});
}

TEST_CASE("a Ref over a caption shows its number, not its saved text", "[fields]") {
    Document document = doc(
        p({refTo(u"b")}), p({seq()}), wrapper(table(row(cell(p({r(u"Figure "), seq({}, u"Figure")}))))),
        p({refTo(u"b")}), p({r(u"see "), refTo(u"b"), field(FieldKind::PageRef, u"PAGEREF b", u"b", u"5")}),
        p({refTo(u"through"), deleted(refTo(u"b"))}));
    document = withBookmark(document, u"b", 7);
    document = withBookmark(document, u"through", 9);
    CHECK(shown(document) ==
          Shown{u"Figure 2", u"1", u"2", u"Figure 2", u"Figure 2", u"-", u"see Figure 25", u"-"});
}

TEST_CASE("Refs in a circle show their saved text, and those that lead into it the text there", "[fields]") {
    Document document = doc(p({r(u"self "), refTo(u"self")}), p({r(u"a "), refTo(u"b")}),
                            p({r(u"b "), refTo(u"c")}), p({r(u"c "), refTo(u"a"), refTo(u"out")}),
                            p({r(u"out "), refTo(u"a", u"\\r")}), p({refTo(u"self"), refTo(u"b")}));
    document = withBookmark(document, u"self", 1);
    document = withBookmark(document, u"a", 2);
    document = withBookmark(document, u"b", 3);
    document = withBookmark(document, u"c", 4);
    document = withBookmark(document, u"out", 5);
    CHECK(shown(document) == Shown{u"-", u"-", u"-", u"-", u"out 0", u"0", u"self saved", u"b saved"});
}

TEST_CASE("a long chain of Refs ends", "[fields]") {
    constexpr std::uint64_t count = 20'000;
    std::vector<Block> chain;
    std::vector<AnchorRecord> bookmarks;
    for (std::uint64_t i = 1; i <= count; ++i) {
        Paragraph link =
            i == count
                ? p(u"end")
                : p({refTo(u"b" + numberText(static_cast<std::uint32_t>(i + 1), NumberFormat::Decimal))});
        link.id = {i};
        const auto length = static_cast<std::uint32_t>(link.text.size());
        chain.push_back(ref(std::move(link)));
        bookmarks.push_back(
            {{{i}, AnchorKind::Bookmark, {{i}, 0}, {{i}, length}},
             ref(AnchorPayload{
                 u"b" + numberText(static_cast<std::uint32_t>(i), NumberFormat::Decimal), {}, {}})});
    }
    Document document = withBody(doc(p()), BlockList(chain));
    document.anchors = ref(AnchorTable(bookmarks));
    CHECK(shown(document).all == std::vector<std::u16string>(count - 1, u"end"));
}

TEST_CASE("Refs that would double their text again and again get no value", "[fields]") {
    std::vector<Block> levels;
    std::vector<AnchorRecord> bookmarks;
    const auto name = [](std::uint64_t i) { return u"b" + std::u16string(i, u'x'); };
    for (std::uint64_t i = 1; i <= 64; ++i) {
        Paragraph twice = i == 1 ? p(u"0123456789") : p({refTo(name(i - 1)), refTo(name(i - 1))});
        twice.id = {i};
        bookmarks.push_back(
            {{{i}, AnchorKind::Bookmark, {{i}, 0}, {{i}, static_cast<std::uint32_t>(twice.text.size())}},
             ref(AnchorPayload{name(i), {}, {}})});
        levels.push_back(ref(std::move(twice)));
    }
    Document document = withBody(doc(p()), BlockList(levels));
    document.anchors = ref(AnchorTable(bookmarks));
    const Shown result = shown(document);
    CHECK(result.all.front() == u"0123456789");
    CHECK(std::ranges::count(result.all, u"-") > 40);
    std::uint64_t total = 0;
    for (const std::u16string& each : result.all)
        total += each.size();
    CHECK(total <= maxReferredText + result.all.size());
}

TEST_CASE("a Ref to the number of a paragraph", "[fields]") {
    const std::vector<Piece> to1{refTo(u"b", u"\\n"), refTo(u"b", u"\\r"), refTo(u"b", u"\\w \\h")};
    std::vector<Piece> to2, others;
    for (const char16_t kind : {u'n', u'r', u'w'})
        to2.push_back(refTo(u"legal", std::u16string(u"\\") + kind));
    for (const char16_t kind : {u'n', u'w'})
        for (const char16_t* name : {u"plain", u"bullet", u"top"})
            others.push_back(refTo(name, std::u16string(u"\\") + kind));
    Document document = withLists(
        doc(item(0, p(to1)), item(1, p(to1)), item(2, p(u"one")), item(2, p(u"target")), item(2, p(to1)),
            item(1, p(to1)), item(0, p(to1)), p(to1),                                              // to 8
            item(0, p(u"x"), 2), item(1, p(u"x"), 2), item(2, p(u"legal"), 2), item(1, p(to2), 2), // to 12
            p(u"plain"), item(0, p(u"bullet"), 3), p(others)));
    document = withBookmark(document, u"b", {{4}, 2}, {{5}, 1});
    document = withBookmark(document, u"legal", 11);
    document = withBookmark(document, u"plain", 13);
    document = withBookmark(document, u"bullet", 14);
    document = withBookmark(document, u"top", 7);
    CHECK(shown(document) == Shown{u"ii",    u"(a)ii",   u"1.(a)ii", // from 1
                                   u"ii",    u"ii",      u"1.(a)ii", // from (a)
                                   u"ii",    u"ii",      u"1.(a)ii", // beside it
                                   u"ii",    u"(a)ii",   u"1.(a)ii", // from (b)
                                   u"ii",    u"1.(a)ii", u"1.(a)ii", // from 2
                                   u"ii",    u"1.(a)ii", u"1.(a)ii", // from no list
                                   u"1.1.1", u"1.1.1",   u"1.1.1",   // which has all in it
                                   u"0",     u"*",       u"2",       u"0", u"*", u"2"});
}

TEST_CASE("the numbers of the levels above a paragraph", "[fields]") {
    Document document = withLists(
        doc(item(1, p(u"x"), 2), item(2, p(u"no level above")), item(0, p(u"x")), item(1, p(u"x")), // to 4
            item(0, p(u"x")), item(2, p(u"skips one")), item(0, p(u"x"), 4), item(1, p(u"x"), 4),   // to 8
            item(2, p(u"half"), 4),
            p({refTo(u"first", u"\\w"), refTo(u"skips", u"\\w"), refTo(u"half", u"\\w"),
               refTo(u"half", u"\\n")})));
    document = withBookmark(document, u"first", 2);
    document = withBookmark(document, u"skips", 6);
    document = withBookmark(document, u"half", 9);
    CHECK(shown(document) == Shown{u"i", u"3.i", u"1.1no 2 1", u"no 2 1"});
}

TEST_CASE("a number follows changes of lists and styles from version to version", "[fields]") {
    Document document =
        withLists(builtIn(p(u"x"), item(0, p(u"target")), p({refTo(u"b", u"\\n"), refTo(u"b", u"\\r")})));
    document = withBookmark(document, u"b", 2);
    FieldValues values = computeFieldValues(document);
    CHECK(shownIn(document, values) == Shown{u"1", u"1"});
    const auto check = [&](const Document& next, const Shown& expected) {
        values = computeFieldValues(next, values);
        CHECK(shownIn(next, values) == expected);
    };
    const ParagraphProps inList = only(&ParagraphProps::numbering, NumId{1});
    const Document second = withBody(document, withParagraph(body(document), {1}, [&](Paragraph& paragraph) {
                                         paragraph.props = ref(inList);
                                     }));
    check(second, {u"2", u"2"});
    Document styled = document;
    StyleSheet sheet = *document.styles;
    for (Ref<Style>& style : sheet.styles)
        if (style->isDefault && style->kind == StyleKind::Paragraph) {
            Style changed = *style;
            changed.paragraph = ref(inList);
            style = ref(std::move(changed));
        }
    styled.styles = ref(std::move(sheet));
    check(document, {u"1", u"1"});
    check(styled, {u"2", u"2"});
    check(document, {u"1", u"1"});
    Document lettered = document;
    Numbering lists = *document.numbering;
    lists.abstracts.front().levels.front().format = NumberFormat::UpperLetter;
    lettered.numbering = ref(std::move(lists));
    check(lettered, {u"A", u"A"});
}

TEST_CASE("a bookmark leaves out deleted ends and rows, and what is beside it", "[fields]") {
    Paragraph joined = p(u"a");
    joined.mark.marks = deleted(r(u"x")).run.marks;
    Row gone = row(cell(p(u"gone")));
    gone.marks = joined.mark.marks;
    Document document = doc(joined, p(u"b"), table(gone, row(cell(p(u"c")))), p({r(u"d"), seq()}), // to 10
                            p({field(FieldKind::PageRef, u"PAGEREF x", u"x", u"7"), seq()}),
                            p({refTo(u"all"), refTo(u"page")}));
    document = withBookmark(document, u"all", {{1}, 0}, {{10}, 1});
    document = withBookmark(document, u"page", 11);
    CHECK(shown(document) == Shown{u"1", u"-", u"2", u"ab\nc\nd", u"72"});
}

TEST_CASE("a Ref does not count as the caption of the same name", "[fields]") {
    CHECK(shown(doc(p({seq(), refTo(u"figure"), seq()}))) == Shown{u"1", u"?saved", u"2"});
}

TEST_CASE("bookmarks far down in a long document", "[fields]") {
    std::vector<Block> many;
    for (std::uint64_t i = 1; i <= 1000; ++i) {
        Paragraph each = i == 1000 ? p({refTo(u"b")}) : p(numberText(static_cast<std::uint32_t>(i), {}));
        each.id = {i};
        many.push_back(ref(std::move(each)));
    }
    const Document document = withBookmark(withBody(doc(p()), BlockList(many)), u"b", {{640}, 0}, {{642}, 3});
    CHECK(shown(document) == Shown{u"640\n641\n642"});
}

TEST_CASE("text that is too long for a Ref gets no value, never a part of it", "[fields]") {
    const auto lengths = [](const Document& document) {
        std::vector<std::size_t> result;
        for (const std::u16string& each : shown(document).all)
            result.push_back(each.size());
        return result;
    };
    const std::size_t half = 600'000;
    Document document = doc(p(std::u16string(half, u'a')), p({r(u"b"), refTo(u"a")}),
                            p({refTo(u"a"), refTo(u"b"), refTo(u"small")}), p(u"small"));
    document = withBookmark(document, u"a", 1);
    document = withBookmark(document, u"b", 2);
    document = withBookmark(document, u"small", 4);
    // The first one shows it; a second time, and with more around it, would be too much.
    CHECK(lengths(document) == std::vector<std::size_t>{half, 1, 1, 5});
    CHECK(shown(document).all[2] == u"-");

    document = doc(p(std::u16string(maxReferredText, u'a')), p({refTo(u"a"), refTo(u"a", u"\\n")}));
    CHECK(shown(withBookmark(document, u"a", 1)) == Shown{u"-", u"0"});
}

TEST_CASE("a bookmark that is read only in part gives no value", "[fields]") {
    const std::u16string tooLong(maxReferredText, u'a');
    // Not the caption before the long text, nor in a chain of Refs.
    Document document = doc(p({r(u"start "), seq()}), p(tooLong), p({r(u"see "), refTo(u"long")}),
                            p({refTo(u"long"), refTo(u"through"), refTo(u"long", u"\\n")}));
    document = withBookmark(document, u"through", 3);
    CHECK(shown(withBookmark(document, u"long", {{1}, 0}, {{2}, 3})) ==
          Shown{u"1", u"start 1\naaa", u"start 1\naaa", u"see start 1\naaa", u"0"});
    CHECK(shown(withBookmark(document, u"long", {{1}, 0}, {{2}, maxReferredText})) ==
          Shown{u"1", u"-", u"-", u"see saved", u"0"});

    // What was read of saved results counts too, even if it is not shown.
    document = doc(p({field(FieldKind::Page, u"PAGE", {}, std::u16string(600'000, u'9'))}),
                   p(std::u16string(500'000, u'a')), p({refTo(u"page", u"\\n"), refTo(u"text")}));
    CHECK(shown(withBookmark(withBookmark(document, u"page", 1), u"text", 2)) == Shown{u"-", u"0", u"-"});

    // Nobody knows whether the rest is deleted too, and so whether there is a target.
    document = doc(p({deleted(r(u"gone"))}), p({deleted(r(tooLong))}), p({refTo(u"b"), refTo(u"b", u"\\n")}));
    CHECK(shown(withBookmark(document, u"b", {{1}, 0}, {{2}, maxReferredText})) == Shown{u"-", u"-"});
}

TEST_CASE("each bookmark is read from its own start, however much is before it", "[fields]") {
    const auto name = [](std::uint32_t i) { return u"b" + numberText(i, NumberFormat::Decimal); };
    constexpr std::uint32_t groups = 2'000;
    std::vector<Piece> pieces, refs;
    std::vector<AnchorRecord> bookmarks;
    Shown expected{};
    for (std::uint32_t i = 0; i < groups; ++i) {
        // Six units. The last one tells the groups apart.
        const std::u16string number = numberText(i + 1, NumberFormat::Decimal);
        for (Piece piece : {r(u"ab"), obj(Break{}), seq(), deleted(seq()),
                            field(FieldKind::Page, u"PAGE", {}, u"p" + number)}) {
            if (i % 2 == 1 && !piece.run.marks)
                piece.run.props = ref(bold());
            pieces.push_back(std::move(piece));
        }
        for (const std::u16string& each : {number, {u"-"}, {u"-"}})
            expected.all.push_back(each);
    }
    for (std::uint32_t i = 0; i < groups; ++i) { // from the b of one group to the a of the next
        const bool isLast = i + 1 == groups;
        bookmarks.push_back(
            {{{i + 1}, AnchorKind::Bookmark, {{1}, i * 6 + 1}, {{1}, i * 6 + (isLast ? 6 : 7)}},
             ref(AnchorPayload{name(i), {}, {}})});
        refs.push_back(refTo(name(i)));
        const std::u16string number = numberText(i + 1, NumberFormat::Decimal);
        expected.all.push_back(std::u16string(u"b").append(number).append(u"p").append(number));
        if (!isLast)
            expected.all.back() += u'a';
    }
    Document document = doc(p(pieces), p(refs));
    document.anchors = ref(AnchorTable(bookmarks));
    CHECK(shown(document) == expected);
}

TEST_CASE("many bookmarks behind many objects take no time for those", "[fields]") {
    constexpr std::uint32_t before = 100'000, count = 20'000;
    std::vector<Piece> pieces(before, obj(Break{BreakKind::Column})), refs;
    pieces.push_back(r(u"x"));
    std::vector<AnchorRecord> bookmarks;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::u16string name = numberText(i, NumberFormat::Decimal);
        bookmarks.push_back({{{i + 1}, AnchorKind::Bookmark, {{1}, before}, {{1}, before + 1}},
                             ref(AnchorPayload{name, {}, {}})});
        refs.push_back(refTo(name));
    }
    Document document = doc(p(pieces), p(refs));
    document.anchors = ref(AnchorTable(bookmarks));
    const FieldValues values = computeFieldValues(document);
    CHECK(values.find({2}, 0)->text == u"x");
    CHECK(values.find({2}, count - 1)->text == u"x");
}

TEST_CASE("caption numbers follow the document after an edit and its undo", "[fields]") {
    Document document = doc(p({r(u"first "), seq()}), p({r(u"second "), seq()}), p({refTo(u"b")}));
    document = withBookmark(document, u"b", 2);
    const Block second = body(document).at(1);
    // Moved to the front: taken out and put back before the first.
    Editor editor(document);
    const StateId saved = editor.takeSaveSnapshot().state;
    editor.markSaved(saved);
    FieldValues values = computeFieldValues(editor.document());
    CHECK(shownIn(editor.document(), values) == Shown{u"1", u"2", u"second 2"});
    CHECK(!editor.isModified());
    CHECK(editor.document() == document);

    REQUIRE(
        editor
            .run({{ReplaceChildren{StoryId{1}, 0, 2, std::vector<Block>{second, body(document).at(0)}}}, {}})
            .ok());
    values = computeFieldValues(editor.document(), values);
    CHECK(shownIn(editor.document(), values) == Shown{u"1", u"2", u"second 1"});
    REQUIRE(editor.undo());
    values = computeFieldValues(editor.document(), values);
    CHECK(shownIn(editor.document(), values) == Shown{u"1", u"2", u"second 2"});
    CHECK(!editor.isModified());

    // Without the bookmark's text there is no target, and undo brings it back.
    REQUIRE(editor.setSelection({{{2}, 0}, {{2}, 8}}).ok());
    REQUIRE(editor.run(deleteSelection(editor.context(), DeleteUnit::GraphemeBefore)).ok());
    values = computeFieldValues(editor.document(), values);
    CHECK(shownIn(editor.document(), values) == Shown{u"1", u"?saved"});
    REQUIRE(editor.undo());
    values = computeFieldValues(editor.document(), values);
    CHECK(shownIn(editor.document(), values) == Shown{u"1", u"2", u"second 2"});
    CHECK(!editor.isModified());
}

TEST_CASE("an instruction is read without failing, whatever it says", "[fields]") {
    const FieldInstruction read = parseInstruction(uR"( TOC \O"1-3"\h \n \t "A \"b\",2" two "x)", u"ont");
    CHECK(read.words == std::vector<std::u16string>{u"TOC", u"two", u"x"});
    REQUIRE(read.switches.size() == 4);
    CHECK(read.find(u'o')->value == u"1-3");
    CHECK(!read.find(u'h')->value);
    CHECK(!read.find(u'n')->value);
    CHECK(read.find(u't')->value == uR"(A "b",2)");
    CHECK(!read.find(u'x'));
    CHECK(parseInstruction(u"A\tB\nC\u00A0\"D\\E\"", u"").words ==
          std::vector<std::u16string>{u"A", u"B", u"C", u"D\\E"});
    CHECK(equalIgnoringCase(u"AZ[", u"az["));
    CHECK(parseInstruction(u"\\", u"").switches.empty());
    CHECK(parseInstruction(u"\"", u"").words == std::vector<std::u16string>{u""});
    CHECK(parseInstruction(u"\"\\", u"").words == std::vector<std::u16string>{u"\\"});

    CHECK(parseNumber(u"007") == 7U);
    CHECK(parseNumber(std::u16string(100, u'9')) == std::numeric_limits<std::uint32_t>::max());
    CHECK(!parseNumber(u""));
    CHECK(!parseNumber(u"1a"));

    const auto levels = [](std::u16string_view text) {
        const LevelRange range = parseLevels(text);
        return std::pair{range.first, range.last};
    };
    CHECK(levels(u"2-4") == std::pair{2U, 4U});
    CHECK(levels(u"3") == std::pair{3U, 3U});
    CHECK(levels(u"2-99999999999") == std::pair{2U, 9U});
    for (const char16_t* text : {u"", u"-", u"3-", u"0-3", u"4-2", u"a-b", u"x-3", u"1-2-3", u"12"})
        CHECK(levels(text) == std::pair{1U, 9U});
}

} // namespace de::test::field_values
