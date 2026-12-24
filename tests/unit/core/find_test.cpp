#include "core/commands/find.h"

#include "core/commands/resolve_revisions.h"
#include "core/commands/sections.h"
#include "support/commands.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Find and replace. support/notation.h explains how the documents are written.
namespace de::test::find {

namespace {

constexpr FindDirection forward = FindDirection::Forward;
constexpr FindDirection backward = FindDirection::Backward;

TextQuery cased(std::u16string text) { return {std::move(text), true, false}; }
TextQuery words(std::u16string text) { return {std::move(text), false, true}; }

// The matches as "paragraph:from-to", with ! if they cannot be replaced. Paragraphs count from 0 in the body.
std::string foundIn(const Document& document, const TextQuery& query) {
    std::vector<BlockId> order;
    eachNode(document.stories->body()->blocks, [&order]([[maybe_unused]] const auto& node) {
        if constexpr (requires { node->runs; })
            order.push_back(node->id);
    });
    std::string result;
    for (const TextMatch& match : findAll(document, query)) {
        const auto place = std::ranges::find(order, match.from.block);
        result += (result.empty() ? "" : " ") + std::to_string(place - order.begin()) + ":" +
                  std::to_string(match.from.offset) + "-" + std::to_string(match.to.offset) +
                  (match.isReplaceable ? "" : "!");
        CHECK(match.from.block == match.to.block);
        CHECK(Editor(document).setSelection({match.from, match.to}).ok());
    }
    return result;
}
std::string found(std::u16string_view text, const TextQuery& query) {
    return foundIn(parse(text).document, query);
}

Command replacing(const TextQuery& query, std::u16string_view text) {
    // NOLINTNEXTLINE(bugprone-exception-escape): a test that throws fails
    return [query, text](const EditContext& context) { return replaceAll(context, query, text).value(); };
}
Command replacingOne(const TextQuery& query, std::u16string_view text) {
    // NOLINTNEXTLINE(bugprone-exception-escape): a test that throws fails
    return [query, text](const EditContext& context) { return replaceMatch(context, query, text).value(); };
}

RunProps hidden() { return only(&RunProps::hidden, true); }

} // namespace

// --- Matches

TEST_CASE("a search can be stopped at each paragraph") {
    const Document document = doc(p(u"a"), p(u"ba"), p(u"c"));
    int asked = 0;
    CHECK(findAll(document, {u"a"}, [&] { return ++asked > 0; }) == findAll(document, {u"a"}));
    CHECK(asked == 3);
    asked = 0;
    CHECK_FALSE(findAll(document, {u"a"}, [&] { return ++asked < 2; }).has_value());
    CHECK(asked == 2);
}

TEST_CASE("find goes across formatting but not across paragraphs") {
    CHECK(found(u"{a c*a*$t$ _cat_} T({cat}|{ca}) {t}", {u"cat"}) == "0:2-5 0:6-9 1:0-3");
    CHECK(found(u"{abc}", {u""}).empty());
    CHECK(found(u"{abc}", {u"abcd"}).empty());
}

TEST_CASE("matches do not overlap and are taken from the start") {
    CHECK(found(u"{aaaaa}", {u"aa"}) == "0:0-2 0:2-4");
    CHECK(found(u"{abababab}", {u"abab"}) == "0:0-4 0:4-8");
    CHECK(found(u"{aabaabaaab}", {u"aabaaa"}) == "0:3-9");
}

TEST_CASE("find ignores case unless it is asked not to") {
    CHECK(found(u"{Cat CAT cat}", {u"cAt"}) == "0:0-3 0:4-7 0:8-11");
    CHECK(found(u"{Cat CAT cat}", cased(u"cat")) == "0:8-11");
}

TEST_CASE("letters that fold to several do not shift a match, nor are they found in part") {
    CHECK(found(u"{\u00DF\u0130 strasse \u00DF Stra\u00DFe x}", {u"stra\u00DFe"}) == "0:3-10 0:13-19");
    CHECK(found(u"{\u00DF\u0130 STRASSE x}", {u"x"}) == "0:11-12");
    CHECK(found(u"{\u00DF s ss}", {u"s"}) == "0:2-3 0:4-5 0:5-6");
    CHECK(found(u"{\u00DF}", cased(u"ss")).empty());
}

TEST_CASE("a match begins and ends between grapheme clusters") {
    CHECK(found(u"{e\u0301 e}", {u"e"}) == "0:3-4");
    CHECK(found(u"{\U0001F469\u200D\U0001F467 \U0001F467}", {u"\U0001F467"}) == "0:6-8");
    CHECK(found(u"{\U0001F467}", {u"\xDC67"}).empty());
    // What is seen begins with an accent, but its deleted letter is still in the paragraph.
    CHECK(found(u"{-e-\u0301x}", {u"\u0301x"}).empty());
}

TEST_CASE("whole words follow the word rules of core") {
    CHECK(found(u"{cat cats concat cat. !cat! cat's cat}", words(u"cat")) == "0:0-3 0:16-19 0:22-25 0:33-36");
    CHECK(found(u"{a cat sat, cat sats}", words(u"cat sat")) == "0:2-9");
    CHECK(found(u"{c*a*t}", words(u"a")).empty());
}

TEST_CASE("deleted and hidden text and field markers are passed over") {
    CHECK(found(u"{c-xx-a@y@t}", {u"cat"}) == "0:0-6");
    CHECK(found(u"{-cat-}", {u"cat"}).empty());
    CHECK(found(u"{-xx-cat-xx-}", {u"cat"}) == "0:2-5");
    const Document some = doc(p({r(u"c"), r(u"cat", hidden()), r(u"at")}));
    CHECK(foundIn(some, {u"cat"}) == "0:0-6");
    CHECK(foundIn(some, words(u"cat")) == "0:0-6");
}

TEST_CASE("pictures, notes and breaks end a match") {
    CHECK(found(u"{ca%t}", {u"cat"}).empty());
    CHECK(found(u"{cat#cat}", words(u"cat")) == "0:0-3 0:4-7");
    CHECK(found(u"{a%}", {u"\uFFFC"}).empty());
}

TEST_CASE("the value of a field is found as a whole, but cannot be replaced") {
    const Document document =
        withBookmark(doc(p({r(u"the "), refTo(u"b"), r(u" now")}), p(u"target")), u"b", 2);
    CHECK(foundIn(document, {u"target"}) == "0:4-5! 1:0-6");
    CHECK(foundIn(document, {u"rge"}) == "0:4-5! 1:2-5");
    CHECK(foundIn(document, {u"e target n"}) == "0:2-7!");
    CHECK(foundIn(document, {u"saved"}).empty()); // the value has taken its place
    const Document page = doc(p({field(FieldKind::Page, u"PAGE", {}, u"12")}));
    CHECK(foundIn(page, {u"1"}) == "0:0-1!");
}

TEST_CASE("text between field markers and in contents lists is what a field shows") {
    CHECK(found(u"{cat <1cat=1cat>1 cat}", {u"cat"}) == "0:0-3 0:5-8! 0:9-12! 0:14-17");
    CHECK(found(u"{<1=1cat} {cat} {cat>1 cat}", {u"cat"}) == "0:2-5! 1:0-3! 2:0-3! 2:5-8");
    CHECK(found(u"F({cat}) {cat}", {u"cat"}) == "0:0-3! 1:0-3");
}

TEST_CASE("cells that a vertical merge hides are passed over, with the fields that end there") {
    const auto merged = [](Paragraph text, VerticalMerge kind) {
        Cell result = cell(std::move(text));
        result.props = ref(only(&CellProps::verticalMerge, kind));
        return result;
    };
    const auto marker = [](MarkerRole role) { return obj(OpaqueInline{emptyOf<OpaqueXml>(), role, {1}}); };
    const Document document =
        doc(table(row(merged(p({marker(MarkerRole::FieldBegin), r(u"cat")}), VerticalMerge::Start)),
                  row(merged(p({r(u"cat"), marker(MarkerRole::FieldSeparate), marker(MarkerRole::FieldEnd)}),
                             VerticalMerge::Continue))),
            p(u"cat"));
    CHECK(foundIn(document, {u"cat"}) == "0:1-4! 2:0-3");
    Editor editor(document);
    REQUIRE(editor.run(replaceAll(editor.context(), {u"cat"}, u"dog").value()).ok());
    CHECK(get<Table>(body(editor.document()), 0) == get<Table>(body(document), 0));
}

// --- Stories and directions

TEST_CASE("the stories are in the order of reading, and only those that are shown") {
    Paragraph first = p({obj(NoteRef{{21}, false}), obj(NoteRef{{20}, false}), r(u"a")});
    first.mark.sectionBreak = ref(only(&SectionProps::headerDefault, StoryId{12}));
    Document document = doc(std::move(first), p(u"a"));
    const auto add = [&document](std::uint64_t id, StoryKind kind) {
        Paragraph paragraph = p(u"a");
        paragraph.id = {id};
        REQUIRE(applyStep(document, SetPart{SetStory{ref(Story{{id}, kind, blocks(paragraph), {}})}}).ok());
    };
    add(10, StoryKind::Header);
    add(11, StoryKind::Footer);
    add(12, StoryKind::Header);
    add(13, StoryKind::Header);
    add(14, StoryKind::Footer);
    add(20, StoryKind::Footnote);
    add(21, StoryKind::Footnote);
    add(22, StoryKind::Footnote); // nothing refers to it
    SectionProps last;
    last.headerFirst = StoryId{10};
    last.footerDefault = StoryId{11};
    last.headerEven = StoryId{13};
    document.finalSection = ref(last);
    const auto blocksOf = [&document] {
        std::vector<std::uint64_t> result;
        for (const TextMatch& match : findAll(document, {u"a"}))
            result.push_back(match.from.block.value);
        return result;
    };
    CHECK(blocksOf() == std::vector<std::uint64_t>{1, 2, 21, 20, 12, 11});
    last.differentFirstPage = true;
    document.finalSection = ref(last);
    DocSettings settings;
    settings.evenAndOddHeaders = true;
    document.settings = ref(settings);
    CHECK(blocksOf() == std::vector<std::uint64_t>{1, 2, 21, 20, 12, 10, 13, 11});
}

TEST_CASE("the next match is behind the place, the one before it ends there, and both go around") {
    const Document document = parse(u"{cat cat} {} {cat}").document;
    const auto at = [&document](std::uint64_t block, std::uint32_t offset, FindDirection direction) {
        const std::optional<TextMatch> match = findText(document, {u"cat"}, {{block}, offset}, direction);
        return match ? std::pair(match->from.block.value, match->from.offset)
                     : std::pair(std::uint64_t{0}, 0U);
    };
    using Place = std::pair<std::uint64_t, std::uint32_t>;
    CHECK(at(1, 0, forward) == Place{1, 0});
    CHECK(at(1, 1, forward) == Place{1, 4});
    CHECK(at(1, 5, forward) == Place{3, 0});
    CHECK(at(2, 0, forward) == Place{3, 0});
    CHECK(at(3, 1, forward) == Place{1, 0});
    CHECK(at(3, 3, backward) == Place{3, 0});
    CHECK(at(3, 2, backward) == Place{1, 4});
    CHECK(at(2, 0, backward) == Place{1, 4});
    CHECK(at(1, 2, backward) == Place{3, 0});
    CHECK(at(99, 0, forward) == Place{1, 0});
    CHECK(at(99, 0, backward) == Place{3, 0});
    CHECK_FALSE(findText(document, {u"dog"}, {{1}, 0}, forward));
}

// --- Replacing

TEST_CASE("replaced text looks like the first character that it replaces") {
    check(u"{a c*at* *c*at ^b}", replacing({u"cat"}, u"doggy"), u"{a doggy *doggy* ^b}");
    check(u"{ca_t_ _cat_ ^}", replacing({u"cat"}, u"dog"), u"{dog _dog_ ^}");
    check(u"{_ca_t ^}", replacing({u"cat"}, u"dog"), u"{dog ^}"); // not all of it was the link
    check(u"{cat} {cat^} {x}", replacing({u"cat"}, u""), u"{} {^} {x}");
    check(u"{c^at}", replacing({u"dog"}, u"x"), u"{c^at}");
    check(u"{^a}", replacing({u"a"}, u"aa"), u"{^aa}"); // what is put in is not searched
    check(u"{^a}", replacing({u"a"}, u"x\r\ny\u0001"), u"{^x~y\uFFFD}");
}

TEST_CASE("a match that reads the same already is left alone") {
    check(u"{^cat Cat}", replacing({u"cat"}, u"cat"), u"{^cat cat}");
    check(u"{^c*a*t}", replacing({u"cat"}, u"cat"), u"{^c*a*t}");
}

TEST_CASE("what is passed over in a match stays") {
    check(u"{^c-xx-a@y@t b}", replacing({u"cat"}, u"dog"), u"{^dog-xx-@y@ b}");
    check(u"{^cat <1c=1a>1t}", replacing({u"cat"}, u"dog"), u"{^dog <1c=1a>1t}"); // a field's result
    Editor editor(doc(p({r(u"c"), r(u"hid", hidden()), r(u"at")})));
    REQUIRE(editor.run(replaceAll(editor.context(), {u"cat"}, u"dog").value()).ok());
    Paragraph wanted = p({r(u"dog"), r(u"hid", hidden())});
    wanted.id = {1};
    CHECK(get<Paragraph>(body(editor.document()), 0) == wanted);
}

TEST_CASE("with tracking on, each match is deleted and the new text is an insertion") {
    check(u"{^a cat cat}", replacing({u"cat"}, u"dog"), u"{^a -cat-+dog+ -cat-+dog+}", StoryKind::Body,
          u"Ann");
    check(u"{^c*a*t}", replacing({u"cat"}, u"dog"), u"{^-c*a*t-+dog+}", StoryKind::Body, u"Ann");
    check(u"{^+cat+}", replacing({u"cat"}, u"dog"), u"{^+dog+}", StoryKind::Body, u"Ann");
    check(u"{^&cat&}", replacing({u"cat"}, u"dog"), u"{^&-cat-&+dog+}", StoryKind::Body, u"Ann");
    check(u"{^c@x@at}", replacing({u"cat"}, u"dog"), u"{^-c-+dog+@x@-at-}", StoryKind::Body, u"Ann");
    check(u"{^cat}", replacing({u"cat"}, u""), u"{^-cat-}", StoryKind::Body, u"Ann");
}

TEST_CASE("bookmarks, comments and controls are not lost with the text that is replaced") {
    const auto rangeAfter = [](AnchorKind kind, std::uint32_t from, std::uint32_t to, bool isTracking) {
        AnchorPayload payload;
        if (kind == AnchorKind::Bookmark)
            payload.name = u"mark";
        else
            payload.xml = emptyOf<OpaqueXml>();
        Document document = withAnchor(doc(p({r(u"a cat b"), r(u"hid", hidden()), r(u" cat")})), {{1}, from},
                                       {{1}, to}, payload, kind);
        REQUIRE(validate(document).empty());
        Editor editor(document);
        editor.setTracking(isTracking);
        REQUIRE(editor.run(replaceAll(editor.context(), {u"cat"}, u"horse").value()).ok());
        CHECK(validate(editor.document()).empty());
        const std::optional<AnchorRecord> now = editor.document().anchors->find({1});
        if (!now)
            return std::string("lost");
        const std::u16string& text = get<Paragraph>(body(editor.document()), 0).text;
        std::string result;
        for (std::uint32_t i = now->anchor.start.offset; i < now->anchor.end.offset; ++i)
            result += static_cast<char>(text.at(i));
        CHECK(editor.undo());
        CHECK(editor.document() == document);
        return result;
    };
    for (const AnchorKind kind : {AnchorKind::Bookmark, AnchorKind::OpaqueRange, AnchorKind::InlineWrapper}) {
        CHECK(rangeAfter(kind, 2, 5, false) == "horse");
        CHECK(rangeAfter(kind, 2, 5, true) == "cathorse");
        CHECK(rangeAfter(kind, 0, 5, false) == "a horse");
        CHECK(rangeAfter(kind, 2, 14, false) == "horse bhid horse");
        CHECK(rangeAfter(kind, 2, 14, true) == "cathorse bhid cathorse");
        CHECK(rangeAfter(kind, 5, 11, false) == " bhid ");
    }
}

TEST_CASE("an anchor over several matches follows each of them") {
    const auto replacedIn = [](std::u16string_view text) {
        AnchorPayload payload;
        payload.name = u"mark";
        const Document document =
            withAnchor(doc(p(u"kkk")), {{1}, 0}, {{1}, 3}, payload, AnchorKind::Bookmark);
        Editor editor(document);
        REQUIRE(editor.run(replaceAll(editor.context(), {u"k"}, text).value()).ok());
        const std::optional<AnchorRecord> now = editor.document().anchors->find({1});
        CHECK(editor.undo());
        CHECK(editor.document() == document);
        return now ? now->anchor.end.offset - now->anchor.start.offset : 0;
    };
    CHECK(replacedIn(u"") == 0);
    CHECK(replacedIn(u"ab") == 6);
}

TEST_CASE("replace all is one step for the text of a story and one for all anchors") {
    // Each step goes over the whole document, so one for each anchor would take seconds.
    std::vector<Block> nodes;
    std::vector<AnchorRecord> records;
    for (std::uint64_t i = 1; i <= 50; ++i) {
        Paragraph paragraph = p(u"a cat and a cat");
        paragraph.id = {i};
        nodes.push_back(ref(std::move(paragraph)));
        AnchorPayload payload;
        payload.name = u"m" + std::u16string(1, static_cast<char16_t>(0x4E00 + i));
        records.push_back({{{i}, AnchorKind::Bookmark, {{i}, 3}, {{i}, 13}}, ref(std::move(payload))});
    }
    Document document = withBody(doc(p()), BlockList(nodes));
    document.anchors = ref(AnchorTable(records));
    Editor editor(document);
    const Transaction transaction = replaceAll(editor.context(), {u"cat"}, u"horse").value();
    CHECK(transaction.steps.size() == 2);
    REQUIRE(editor.run(transaction).ok());
    CHECK(editor.document().anchors->size() == 50);
    const Anchor& last = editor.document().anchors->anchors().back(); // is now around "horse and a "
    CHECK(last.start == Position{{50}, 2});
    CHECK(last.end == Position{{50}, 14});
    REQUIRE(editor.undo());
    CHECK(editor.document() == document);
}

TEST_CASE("replace all takes the limit for new text") {
    Document document = doc(p(std::u16string(30'000, u'a')));
    Editor editor(document);
    const Result<Transaction> result = replaceAll(editor.context(), {u"a"}, std::u16string(1'000, u'b'));
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == ErrorCode::LimitExceeded);
    CHECK(replaceAll(editor.context(), {u"a"}, u"bb").ok());
}

TEST_CASE("replacing one match needs the selection to be that match") {
    check(u"{cat [cat] cat}", replacingOne({u"cat"}, u"horse"), u"{cat horse^ cat}");
    check(u"{cat ]cat[ cat}", replacingOne({u"cat"}, u"horse"), u"{cat horse^ cat}");
    check(u"{[cat]}", replacingOne({u"cat"}, u"horse"), u"{-cat-+horse+^}", StoryKind::Body, u"Ann");
    check(u"{cat [ca]t cat}", replacingOne({u"cat"}, u"horse"), u"{cat [ca]t cat}");
    check(u"{^cat}", replacingOne({u"cat"}, u"horse"), u"{^cat}");
    check(u"{[cat} {b]}", replacingOne({u"cat"}, u"horse"), u"{[cat} {b]}");
    check(u"F({[cat]}) {}", replacingOne({u"cat"}, u"horse"), u"F({[cat]}) {}");
}

} // namespace de::test::find
