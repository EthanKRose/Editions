#include "support/resolve.h"

#include "core/model/revisions.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Accepting and rejecting tracked changes: text and paragraphs, rule by rule of SPEC 6.5. support/notation.h
// explains how the documents are written: +inserted by Ann+ &by Bo&, -deleted by Ann- @by Bo@.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::resolving {

namespace {

void checkBoth(std::u16string_view before, std::u16string_view accepted, std::u16string_view rejected) {
    check(before, accept(), accepted);
    check(before, reject(), rejected);
}

RevisionFilter ann() { return by(u"Ann"); }
RevisionFilter bo() { return by(u"Bo"); }
RevisionFilter insertions() { return only(RevisionKind::Insertion); }
RevisionFilter deletions() { return only(RevisionKind::Deletion); }
RevisionFilter formatting() { return only(RevisionKind::Formatting); }

} // namespace

// --- The command

TEST_CASE("resolving is one undo step with its own label, and is never tracked") {
    const Marked start = parse(u"{a+b+c-d-^}+ {e}- {f}");
    for (const Resolution resolution : {Resolution::Accept, Resolution::Reject}) {
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(true);
        editor.setAuthor(u"Bo");
        REQUIRE(editor.run(resolveRevisions(editor.context(), {}, resolution)).ok());
        const bool isAccept = resolution == Resolution::Accept;
        CHECK(print(editor.document(), editor.selection()) == (isAccept ? "{abc^} {ef}" : "{acd^e} {f}"));
        CHECK(editor.undoLabel() == (isAccept ? UndoLabel::AcceptChanges : UndoLabel::RejectChanges));
        REQUIRE(editor.undo());
        CHECK(editor.document() == start.document);
        CHECK_FALSE(editor.undoLabel());
    }
}

TEST_CASE("without a change that is meant, resolving has no steps") {
    checkBoth(u"{a^b} T({c}) {}", u"{a^b} T({c}) {}", u"{a^b} T({c}) {}");
    check(u"{a^+b+} {c}+", accept(bo()), u"{a^+b+} {c}+");
    check(u"{a^+b+} {c}+", reject(deletions()), u"{a^+b+} {c}+");
    check(u"{[a]+b+}", selected(Resolution::Accept), u"{[a]+b+}");
    // An end that is nowhere, or in another story.
    Editor editor(parse(u"{+a+#}").document);
    for (const BlockId other : {BlockId{77}, BlockId{200000}}) {
        const RevisionFilter filter{TextRange{{{1}, 0}, {other, 1}}, {}, {}};
        CHECK(resolveRevisions(editor.context(), filter, Resolution::Accept).steps.empty());
    }
}

TEST_CASE("resolving keeps the selection where it was in the text") {
    checkBoth(u"{a[+b+c]d}", u"{a[bc]d}", u"{a[c]d}");
    checkBoth(u"{a]-b-c[d}", u"{a]c[d}", u"{a]bc[d}");
    checkBoth(u"{a+b^c+d}", u"{ab^cd}", u"{a^d}");
    checkBoth(u"{a}- {b^c}", u"{ab^c}", u"{a} {b^c}");
    check(u"{a} T(-{-b^-}-) {c}", accept(), u"{a^} {c}");
    check(u"T(-{-b^-}-) {c}", accept(), u"{^c}");
    check(u"{a}+ {^}- T({b}) {}", accept(), u"{a} T({^b}) {}");
    check(u"{e^-x-\u0301}", accept(), u"{e\u0301^}"); // not inside a cluster
}

TEST_CASE("resolving works in every story") {
    check(u"{a^-b-}- {c}", accept(), u"{a^c}", StoryKind::Header);
    check(u"{a^+b+}+ {c}", reject(), u"{a^c}", StoryKind::Footnote);
    check(u"{a^+b+}+ {c}", reject(), u"{a^c}", StoryKind::Comment);
}

// --- Step 1: property changes

TEST_CASE("accepting a change of formatting drops the record, rejecting gives the old formatting back") {
    checkBoth(u"{^a\"*b*\"c}", u"{^a*b*c}", u"{^abc}");
    checkBoth(u"c{^a}p", u"c{^a}", u"{^a}");
    checkBoth(u"{^a}b\" {}", u"{^a}b {}", u"{^a} {}");
    check(u"{^\"*a*\"`$b$`}", accept(ann()), u"{^*a*`$b$`}");
    check(u"{^\"*a*\"`$b$`}", reject(bo()), u"{^\"*a*\"b}");
    check(u"c{^+\"*a*\"+}p", reject(formatting()), u"{^+a+}");
    check(u"c{^+\"*a*\"+}p", accept(formatting()), u"c{^+*a*+}");
}

TEST_CASE("a record that changes nothing goes with both resolutions") {
    checkBoth(u"{^\"a\"}p", u"{^a}", u"{^a}");
}

TEST_CASE("a change of section properties is resolved like the others") {
    const auto info = ref(RevisionInfo{u"Ann", "2026"});
    const SectionProps old = only(&SectionProps::pageWidth, fromPoints(100));
    SectionProps now = only(&SectionProps::pageWidth, fromPoints(200));
    const SectionProps plain = now;
    now.propsChange = ref(PropsChange<SectionProps>{info, ref(old)});
    Paragraph first = p(u"a");
    first.mark.sectionBreak = ref(now);
    Document document = doc(first, p(u"b"));
    document.finalSection = ref(now);
    const auto run = [&](const RevisionFilter& filter, Resolution resolution) {
        Editor editor(document);
        REQUIRE(editor.run(resolveRevisions(editor.context(), filter, resolution)).ok());
        const Document after = editor.document();
        REQUIRE(editor.undo());
        CHECK(editor.document() == document);
        return std::pair(*get<Paragraph>(body(after), 0).mark.sectionBreak, *after.finalSection);
    };
    CHECK(run({}, Resolution::Accept) == std::pair(plain, plain));
    CHECK(run({}, Resolution::Reject) == std::pair(old, old));
    CHECK(run({TextRange{{{1}, 0}, {{1}, 0}}, {}, {}}, Resolution::Reject) == std::pair(old, now));
    CHECK(run({TextRange{{{2}, 0}, {{2}, 1}}, {}, {}}, Resolution::Accept) == std::pair(now, plain));
}

// --- Step 2: content

TEST_CASE("accepting keeps inserted text and removes deleted text, rejecting does the opposite") {
    checkBoth(u"{^a+b+c-d-e}", u"{^abce}", u"{^acde}");
    checkBoth(u"{^+a+}", u"{^a}", u"{^}");
    checkBoth(u"{^a-%-b+#+c}", u"{^ab#c}", u"{^a%bc}");
}

TEST_CASE("text that is inserted and deleted, under each filter") {
    checkBoth(u"{^x+@a@+}", u"{^x}", u"{^x}");
    check(u"{^x+@a@+}", accept(ann()), u"{^x@a@}"); // an ordinary tracked deletion
    check(u"{^x+@a@+}", accept(bo()), u"{^x}");
    check(u"{^x+@a@+}", reject(ann()), u"{^x}"); // whatever happens to the deletion
    check(u"{^x+@a@+}", reject(bo()), u"{^x+a+}");
    check(u"{^x+@a@+}", accept(insertions()), u"{^x@a@}");
    check(u"{^x+@a@+}", accept(deletions()), u"{^x}");
    check(u"{^x+@a@+}", reject(insertions()), u"{^x}");
    check(u"{^x+@a@+}", reject(deletions()), u"{^x+a+}");
    check(u"{^x+@a@+}", accept(formatting()), u"{^x+@a@+}");
}

TEST_CASE("the saved result of a field is resolved with the field") {
    const auto marks = [](std::string_view signs) {
        notation::RevisionFlags flags{};
        for (const char sign : signs)
            notation::toggle(flags, static_cast<char16_t>(sign));
        return notation::marksOf(flags);
    };
    const auto cached = [&](const std::vector<std::pair<std::u16string, std::string_view>>& parts) {
        std::vector<Piece> pieces;
        for (const auto& [text, signs] : parts) {
            pieces.push_back(r(text));
            pieces.back().run.marks = marks(signs);
        }
        return test::slice(pieces);
    };
    Field field;
    field.cached = cached({{u"a", ""}, {u"b", "+"}, {u"c", "-"}, {u"d", "@"}});
    const Document document = doc(p({obj(field), r(u"x")}));
    const auto after = [&](const RevisionFilter& filter, Resolution resolution) {
        Editor editor(document);
        REQUIRE(editor.run(resolveRevisions(editor.context(), filter, resolution)).ok());
        return std::get<Ref<Field>>(get<Paragraph>(body(editor.document()), 0).objects[0])->cached;
    };
    CHECK(after({}, Resolution::Accept) == cached({{u"ab", ""}}));
    CHECK(after({}, Resolution::Reject) == cached({{u"acd", ""}}));
    CHECK(after(ann(), Resolution::Accept) == cached({{u"ab", ""}, {u"d", "@"}}));
    CHECK(after({TextRange{{{1}, 1}, {{1}, 2}}, {}, {}}, Resolution::Accept) == field.cached);
}

TEST_CASE("a field stays when a field in its saved result loses a marker") {
    const auto marker = [](MarkerRole role) { return obj(OpaqueInline{emptyOf<OpaqueXml>(), role, {1}}); };
    const auto withMark = [](Piece piece) {
        piece.run.marks = notation::marksOf({false, false, true, false}); // deleted by Ann
        return piece;
    };
    Field inner;
    inner.cached = test::slice({r(u"n"), marker(MarkerRole::FieldEnd)});
    Field field;
    field.cached = test::slice({r(u"a"), withMark(marker(MarkerRole::FieldBegin)), r(u"b"),
                                marker(MarkerRole::FieldSeparate), r(u"c"), obj(inner), r(u"d")});
    const Document document = doc(p({r(u"x"), obj(field), r(u"y")}));
    REQUIRE(validate(document).empty());
    Editor editor(document);
    REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
    const Paragraph now = get<Paragraph>(body(editor.document()), 0);
    CHECK(now.text == u"x\uFFFCy");
    Field left;
    left.cached = test::slice({r(u"n")});
    REQUIRE(now.objects.size() == 1);
    CHECK(std::get<Ref<Field>>(now.objects[0])->cached == test::slice({r(u"abc"), obj(left), r(u"d")}));
    REQUIRE(editor.undo());
    CHECK(editor.document() == document);
}

TEST_CASE("only a marker goes from a saved result outside the range") {
    const auto marker = [](MarkerRole role) { return obj(OpaqueInline{emptyOf<OpaqueXml>(), role, {1}}); };
    const auto withMark = [](Piece piece) {
        piece.run.marks = notation::marksOf({false, false, true, false}); // deleted by Ann
        return piece;
    };
    Field field;
    field.cached = test::slice({withMark(r(u"a")), marker(MarkerRole::FieldEnd), r(u"b")});
    const Document document = doc(p(
        {withMark(marker(MarkerRole::FieldBegin)), r(u"x"), marker(MarkerRole::FieldSeparate), obj(field)}));
    Editor editor(document);
    const RevisionFilter first{TextRange{{{1}, 0}, {{1}, 1}}, {}, {}};
    REQUIRE(editor.run(resolveRevisions(editor.context(), first, Resolution::Accept)).ok());
    const Paragraph now = get<Paragraph>(body(editor.document()), 0);
    CHECK(now.text == u"x\uFFFC");
    REQUIRE(now.objects.size() == 1);
    CHECK(std::get<Ref<Field>>(now.objects[0])->cached == test::slice({withMark(r(u"a")), r(u"b")}));
}

TEST_CASE("a field marker that goes takes its partners along") {
    check(u"{^a-<1-b} {c>1d}", accept(), u"{^ab} {cd}");
    check(u"{^a-<1-b} {c>1d}", reject(), u"{^a<1b} {c>1d}");
    check(u"{^a+<1+b&=1&c&>1&}", reject(ann()), u"{^abc}");
    check(u"{^a} T(-{b<1}-) {c>1d}", accept(), u"{^a} {cd}");
    check(u"{^a@<1@} {>1}@ T({b}) {}", accept(), u"{^a} T({b}) {}"); // empty without the marker
}

// --- Step 4: paragraph ends

TEST_CASE("a paragraph whose end goes is joined with the next one") {
    checkBoth(u"{^a}- {b}", u"{^ab}", u"{^a} {b}");
    checkBoth(u"{^a}+ {b}", u"{^a} {b}", u"{^ab}");
    checkBoth(u"{^a}- {b}S {c}", u"{^ab}S {c}", u"{^a} {b}S {c}"); // with the end of the second
    checkBoth(u"{^a}S- {b} {c}", u"{^ab} {c}", u"{^a}S {b} {c}");
    checkBoth(u"{^a}- {b}+ {c}- {d}", u"{^ab} {cd}", u"{^a} {bc} {d}");
}

TEST_CASE("the first paragraph with text gives the look, from the last end to the first") {
    check(u"H{^a}- c{b}", accept(), u"H{^ab}");
    check(u"H{^}- c{b}", accept(), u"c{^b}");
    check(u"H{^-a-}- c{b}", accept(), u"c{^b}");
    check(u"H{^}- c{}- L{}- Q{b} {}", accept(), u"Q{^b} {}");
    check(u"{^}- H{a}- c{b}", accept(), u"H{^ab}");
    check(u"{^}+ H{a}+ c{b}", reject(), u"H{^ab}");
    // Text that is still marked as deleted does not count, so that the order of resolving does not matter.
    check(u"H{^@a@}- c{b}", accept(ann()), u"c{^@a@b}");
    check(u"H{^-a-}+ c{b}", reject(insertions()), u"c{^-a-b}");
}

TEST_CASE("a paragraph end that is inserted and deleted goes in both ways") {
    checkBoth(u"{^a}+- {b}", u"{^ab}", u"{^ab}");
    checkBoth(u"{^a}+@ {b}", u"{^ab}", u"{^ab}");
    check(u"{^a}+@ {b}", accept(ann()), u"{^a}@ {b}");
    check(u"{^a}+@ {b}", accept(bo()), u"{^ab}");
    check(u"{^a}+@ {b}", reject(ann()), u"{^ab}");
    check(u"{^a}+@ {b}", reject(bo()), u"{^a}+ {b}");
}

TEST_CASE("a paragraph end before anything but a paragraph has nothing to join with") {
    // With text the paragraph stays, and its end is untracked.
    checkBoth(u"{^a}- T({b}) {}", u"{^a} T({b}) {}", u"{^a} T({b}) {}");
    checkBoth(u"{^a}+ T({b}) {}", u"{^a} T({b}) {}", u"{^a} T({b}) {}");
    checkBoth(u"{^a}- O {}", u"{^a} O {}", u"{^a} O {}");
    checkBoth(u"{^a}- W({b}) F({c}-) {}", u"{^a} W({b}) F({c}) {}", u"{^a} W({b}) F({c}) {}");
    checkBoth(u"{x} {^a}-", u"{x} {^a}", u"{x} {^a}");
    checkBoth(u"T({^a}-|{}+) {}", u"T({^a}|{}) {}", u"T({^a}|{}) {}");
    check(u"{^a}-` T({b}) {}", accept(ann()), u"{^a}` T({b}) {}"); // a change of its look is another change
    // An empty one goes, unless it is the last block.
    checkBoth(u"{x} {^}- T({b}) {}", u"{x} T({^b}) {}", u"{x} {^} T({b}) {}");
    checkBoth(u"{x} {^+a+}+ T({b}) {}", u"{x} {^a} T({b}) {}", u"{x} T({^b}) {}");
    check(u"{x} {^-a-}- W({b}) {}", accept(), u"{x} W({^b}) {}");
    check(u"{x} {^-a-}- O {b}", accept(), u"{x^} O {b}");
    check(u"{^-a-}- {}- O {b}", accept(), u"O {^b}");
    check(u"W({^-a-}-) {b}", accept(), u"W({^}) {b}");
    check(u"T({^-a-}-) {b}", accept(), u"T({^}) {b}");
}

TEST_CASE("a contents list keeps the paragraph that it starts with") {
    check(u"F({^}- T({a}) {})", accept(), u"F({^} T({a}) {})");
    check(u"F({^}- {}- T({a}) {})", accept(), u"F({^} T({a}) {})");
    check(u"F(W({^}- T({a}) {}) {})", accept(), u"F(W({^} T({a}) {}) {})");
    check(u"F({^}- W({a}) {})", accept(), u"F(W({^a}) {})");
    check(u"F({^}- W({}- T({a}) {}) {})", accept(), u"F({^} W(T({a}) {}) {})");
    check(u"F({b} {^}- T({a}) {})", accept(), u"F({b} T({^a}) {})");
}

TEST_CASE("a deletion around a whole table joins what is before it and behind it") {
    checkBoth(u"{^a-b-}- T(-{-c-}-|{-d-}- / -{-e-}-) {-f-g}", u"{^ag}", u"{^ab} T({c}|{d} / {e}) {fg}");
    checkBoth(u"{^a+b+}+ T(+{+c+}+) {+f+g}", u"{^ab} T({c}) {fg}", u"{^ag}");
    check(u"{^a}- T(-{-b-}-) T({c}) {}", accept(), u"{^a} T({c}) {}");
    check(u"{^}- T(-{-b-}-) T({c}) {}", accept(), u"T({^c}) {}");
}

// --- Enter

TEST_CASE("the end that Enter inserted and what it changed in the next paragraph are one change") {
    checkBoth(u"H{^a}+ N{b}p", u"H{^a} N{b}", u"H{^ab}");
    // Also if the filter names only one of the two.
    const auto enter = [](std::u16string_view before) {
        const Marked start = parse(before);
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(true);
        editor.setAuthor(u"Ann");
        REQUIRE(editor.run(splitParagraph(editor.context())).ok());
        return editor.document();
    };
    const auto after = [&](std::u16string_view before, const Command& command) {
        Editor editor(enter(before));
        REQUIRE(editor.run(command(editor.context())).ok());
        return print(editor.document(), {});
    };
    CHECK(print(enter(u"H{a^}"), {}) == "H{a}+ N{}p");
    for (const RevisionFilter& filter : {insertions(), formatting(), ann(), RevisionFilter()}) {
        CHECK(after(u"H{a^}", accept(filter)) == "H{a} N{}");
        CHECK(after(u"H{a^}", reject(filter)) == "H{a}");
        CHECK(after(u"H{^}b", reject(filter)) == "H{}b");
    }
    // By a range in only one of the two.
    for (const std::uint64_t block : {std::uint64_t{1}, std::uint64_t{2}}) {
        const RevisionFilter there{TextRange{{{block}, 0}, {{block}, 0}}, {}, {}};
        CHECK(after(u"H{^}", accept(there)) == (block == 1 ? "H{}+ N{}p" : "H{} N{}"));
        CHECK(after(u"H{^}", reject(there)) == (block == 1 ? "H{}+ N{}p" : "H{}"));
    }
    // An older change of the paragraph is one of its own.
    CHECK(print(enter(u"H{a^}q"), {}) == "H{a}+q N{}p");
    CHECK(after(u"H{a^}q", reject(ann())) == "H{a}q");
    CHECK(after(u"H{a^}q", accept(ann())) == "H{a}q N{}");
    CHECK(after(u"H{a^}q", reject()) == "{a}");
    CHECK(after(u"H{a^}b`", reject(ann())) == "H{a}b`");
    CHECK(after(u"H{^}q", reject(ann())) == "H{}q");
    // It can be the look of the end alone that changed.
    CHECK(print(enter(u"{a^}b"), {}) == "{a}b+ {}\"");
    CHECK(after(u"{a^}b", accept(formatting())) == "{a}b {}");
    CHECK(after(u"{a^}b", reject(formatting())) == "{a}b");
}

TEST_CASE("only the paragraph directly after an inserted end belongs to it") {
    const auto info = ref(RevisionInfo{u"Ann", "2026"});
    const auto withEnd = [](std::u16string text, const Ref<RevisionInfo>& by, std::optional<MoveId> move) {
        Paragraph result = p(std::move(text));
        result.mark.marks = ref(RevisionMarks{ChangeMark{by, move}, {}, {}});
        return result;
    };
    const auto withRecord = [](std::u16string text, const Ref<RevisionInfo>& by) {
        Paragraph result = p(std::move(text));
        result.propsChange =
            ref(PropsChange<ParagraphProps>{by, ref(only(&ParagraphProps::style, "Heading"))});
        return result;
    };
    const auto after = [](const Document& document, const RevisionFilter& filter) {
        Editor editor(document);
        REQUIRE(editor.run(resolveRevisions(editor.context(), filter, Resolution::Accept)).ok());
        return print(editor.document(), {});
    };
    const Document apart =
        doc(withEnd(u"a", info, {}), table(row(cell(p(u"t")))), withRecord(u"b", info), p(u"c"));
    CHECK(after(apart, insertions()) == "{a} T({t}) {b}p {c}");
    CHECK(after(apart, formatting()) == "{a}+ T({t}) {b} {c}");

    // A record brings its paragraph end, that the other half of its move, and that its own record.
    const auto other = ref(RevisionInfo{u"Ann", "2027"});
    const Document chain = doc(withEnd(u"a", info, MoveId{7}), withRecord(u"b", info),
                               withEnd(u"c", other, MoveId{7}), withRecord(u"d", other));
    CHECK(after(chain, {TextRange{{{4}, 0}, {{4}, 0}}, {}, RevisionKind::Formatting}) == "{a} {b} {c} {d}");
}

TEST_CASE("resolving a paragraph end leaves the changes of others to its paragraphs") {
    check(u"{^a}+ c{b}q", accept(ann()), u"{^a} c{b}q");
    check(u"{^}+ c{b}q", reject(ann()), u"c{^b}q");
    check(u"{^}+ c{b}q", reject(bo()), u"{^}+ {b}");
    check(u"{^a}+` {b}", accept(ann()), u"{^a}` {b}");
}

// --- Moves

TEST_CASE("both halves of a move are resolved together") {
    const auto moved = [](bool isInserted, std::u16string text) {
        const auto info = ref(RevisionInfo{u"Ann", "2026"});
        const ChangeMark half{info, MoveId{7}};
        Piece piece = r(std::move(text));
        piece.run.marks = isInserted ? ref(RevisionMarks{half, {}, {}}) : ref(RevisionMarks{{}, half, {}});
        return piece;
    };
    Piece other = r(u"z");
    other.run.marks = notation::insertedByAnn();
    const Document document =
        doc(p({r(u"a"), moved(false, u"b")}), p({r(u"c"), moved(true, u"b"), r(u"d"), other}));
    REQUIRE(validate(document).empty());
    const auto after = [&](const RevisionFilter& filter, Resolution resolution) {
        Editor editor(document);
        REQUIRE(editor.run(resolveRevisions(editor.context(), filter, resolution)).ok());
        return print(editor.document(), {});
    };
    // Each half alone is enough.
    const RevisionFilter from{TextRange{{{1}, 1}, {{1}, 2}}, {}, {}};
    const RevisionFilter to{TextRange{{{2}, 1}, {{2}, 2}}, {}, {}};
    for (const RevisionFilter& filter : {from, to, deletions()}) {
        CHECK(after(filter, Resolution::Accept) == "{a} {cbd+z+}");
        CHECK(after(filter, Resolution::Reject) == "{ab} {cd+z+}");
    }
    CHECK(after(insertions(), Resolution::Accept) == "{a} {cbdz}");
    const RevisionFilter beside{TextRange{{{1}, 0}, {{1}, 1}}, {}, {}};
    CHECK(after(beside, Resolution::Accept) == print(document, {}));
    CHECK(after(bo(), Resolution::Accept) == print(document, {}));
}

// --- Anchors

TEST_CASE("anchors do what they do when the same text is deleted") {
    checkBoth(u"{^a(b-c-d)e}", u"{^a(bd)e}", u"{^a(bcd)e}");
    checkBoth(u"{^a(-b-)c}", u"{^ac}", u"{^a(b)c}");
    checkBoth(u"{^a}- {b(c)-d-(e)}", u"{^ab(c)(e)}", u"{^a} {b(c)d(e)}");
    checkBoth(u"{^+a+}+ {(b)}", u"{^a} {(b)}", u"{^(b)}");

    const auto withRange = [](std::u16string_view text, AnchorKind kind, Position start, Position end) {
        Document document = parse(text).document;
        AnchorPayload payload;
        payload.name = u"x";
        payload.xml = emptyOf<OpaqueXml>();
        document.anchors = ref(AnchorTable({AnchorRecord{{{9}, kind, start, end}, ref(payload)}}));
        REQUIRE(validate(document).empty());
        return document;
    };
    const auto rangeAfter = [](const Document& document) -> std::optional<Anchor> {
        Editor editor(document);
        REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
        const Document now = editor.document();
        REQUIRE(editor.undo());
        CHECK(editor.document() == document);
        REQUIRE(editor.redo());
        CHECK(editor.document() == now);
        return now.anchors->size() == 0 ? std::nullopt : std::optional(now.anchors->anchors()[0]);
    };
    const auto places = [&](std::u16string_view text, AnchorKind kind, Position start, Position end) {
        const std::optional<Anchor> range = rangeAfter(withRange(text, kind, start, end));
        return range ? std::optional(std::pair(range->start, range->end)) : std::nullopt;
    };
    constexpr auto bookmark = AnchorKind::Bookmark;
    constexpr auto opaqueRange = AnchorKind::OpaqueRange;
    const auto at = [](std::uint64_t block, std::uint32_t offset) { return Position{{block}, offset}; };
    // {a}1 {-b-}2 {c}3
    constexpr std::u16string_view three = u"{a}- {-b-}- {c}";
    CHECK(places(three, bookmark, at(1, 0), at(3, 1)) == std::pair(at(1, 0), at(1, 2)));
    CHECK(places(three, bookmark, at(1, 1), at(3, 0)) == std::nullopt); // the whole range is deleted
    CHECK(places(three, opaqueRange, at(1, 1), at(3, 0)) == std::pair(at(1, 1), at(1, 1)));
    CHECK(places(three, bookmark, at(2, 1), at(2, 1)) == std::pair(at(1, 1), at(1, 1))); // it was empty
    // {a}1 {-b-}2 {c}3 with something between the last two: a range from before it to where it ended.
    for (const std::u16string_view text : {u"{ax}- {-b-}- W({c}) {}", u"{ax}- {-b-}- T({c}) {}"}) {
        const Position end = at(text.find(u'W') != text.npos ? 4 : 6, 0);
        CHECK(places(text, bookmark, at(1, 1), at(2, 1)) == std::pair(at(1, 1), at(1, 2)));
        CHECK(places(text, opaqueRange, at(2, 0), at(2, 1)) == std::pair(at(1, 2), at(1, 2)));
        CHECK(places(text, opaqueRange, at(2, 0), end) == std::pair(at(1, 2), end));
    }
    // {a}1 T2 row3 cell4 {-b-}5 row6 cell7 {c}8 {d}9
    constexpr std::u16string_view rows = u"{a} T(-{-b-}- / {c}) {d}";
    CHECK(places(rows, bookmark, at(5, 0), at(5, 1)) == std::nullopt);
    CHECK(places(rows, opaqueRange, at(5, 0), at(5, 1)) == std::pair(at(1, 1), at(1, 1)));
    CHECK(places(rows, bookmark, at(5, 0), at(8, 1)) == std::pair(at(1, 1), at(8, 1)));
    constexpr std::u16string_view first = u"T(-{-b-}- / {c}) {d}"; // no paragraph before it
    CHECK(places(first, bookmark, at(4, 0), at(7, 1)) == std::pair(at(7, 0), at(7, 1)));
}

TEST_CASE("an anchor does not move into an inserted table that may go again") {
    AnchorPayload payload;
    payload.xml = emptyOf<OpaqueXml>();
    Document document = parse(u"{x} {-a-}- T(+{+b+}+) {c}").document;
    const Anchor range{{9}, AnchorKind::OpaqueRange, {{2}, 0}, {{2}, 1}};
    document.anchors = ref(AnchorTable({AnchorRecord{range, ref(std::move(payload))}}));
    Editor editor(document);
    REQUIRE(editor.run(resolveRevisions(editor.context(), deletions(), Resolution::Accept)).ok());
    CHECK(print(editor.document(), {}) == "{x} T(+{+b+}+) {c}");
    CHECK(editor.document().anchors->anchors()[0].start == Position{{7}, 0});
}

TEST_CASE("the deleted end of the cell before does not take an anchor out of its cell or into a table") {
    // T1 row2 cell3 {-a-}4 cell5 {-b-}6 T7 row8 cell9 {y}10 {z}11 {}12
    AnchorPayload payload;
    payload.xml = emptyOf<OpaqueXml>();
    Document document = parse(u"T({-a-}-|{-b-}- T(+{+y+}+) {z}) {}").document;
    const Anchor range{{9}, AnchorKind::OpaqueRange, {{6}, 0}, {{6}, 1}};
    document.anchors = ref(AnchorTable({AnchorRecord{range, ref(std::move(payload))}}));
    Editor editor(document);
    REQUIRE(editor.run(resolveRevisions(editor.context(), deletions(), Resolution::Accept)).ok());
    CHECK(print(editor.document(), {}) == "T({} | T(+{+y+}+) {z}) {}");
    CHECK(editor.document().anchors->anchors()[0].start == Position{{11}, 0});
}

TEST_CASE("an anchor that ends in an inserted table stays around what is left of its range") {
    const auto at = [](std::uint64_t block, std::uint32_t offset) { return Position{{block}, offset}; };
    using Ends = std::pair<Position, Position>;
    const auto after = [](std::u16string_view text, AnchorKind kind, const Ends& ends,
                          const Command& command) {
        Document document = parse(text).document;
        Paragraph note = p(u"comment");
        note.id = {100};
        document = withStory(std::move(document), {{2}, StoryKind::Comment, blocks(note), {}});
        Comment comment;
        comment.id = {1};
        comment.story = {2};
        document.comments = ref(CommentTable({comment}));
        AnchorPayload payload;
        if (kind == AnchorKind::Bookmark)
            payload.name = u"x";
        else if (kind == AnchorKind::CommentRange)
            payload.comment = {1};
        else
            payload.xml = emptyOf<OpaqueXml>();
        document.anchors =
            ref(AnchorTable({AnchorRecord{{{9}, kind, ends.first, ends.second}, ref(std::move(payload))}}));
        REQUIRE(validate(document).empty());
        Editor editor(document);
        REQUIRE(editor.run(command(editor.context())).ok());
        const Document now = editor.document();
        CHECK(validate(now).empty());
        REQUIRE(editor.undo());
        CHECK(editor.document() == document);
        const std::optional<AnchorRecord> found = now.anchors->find({9});
        return found ? std::optional(Ends(found->anchor.start, found->anchor.end)) : std::nullopt;
    };
    // {x}1 {}2 T3 row4 cell5 {c}6 {z}7
    constexpr std::u16string_view deleted = u"{x} {}- T(&{&c&}&) {z}";
    constexpr std::u16string_view inserted = u"{x} {}+ T(&{&c&}&) {z}";
    const std::vector<std::pair<std::u16string_view, Command>> cases{
        {deleted, accept(ann())}, {deleted, accept(deletions())}, {inserted, reject(ann())}};
    for (const auto& [text, command] : cases) {
        for (const AnchorKind kind :
             {AnchorKind::Bookmark, AnchorKind::CommentRange, AnchorKind::OpaqueRange}) {
            CHECK(after(text, kind, {at(2, 0), at(6, 1)}, command) == Ends(at(6, 0), at(6, 1)));
            CHECK(after(text, kind, {at(1, 1), at(6, 1)}, command) == Ends(at(1, 1), at(6, 1)));
            CHECK(after(text, kind, {at(1, 0), at(2, 0)}, command) == Ends(at(1, 0), at(7, 0)));
            CHECK(after(text, kind, {at(2, 0), at(7, 1)}, command) == Ends(at(7, 0), at(7, 1)));
        }
        // Only the paragraph end was in it.
        CHECK(after(text, AnchorKind::Bookmark, {at(2, 0), at(6, 0)}, command) == std::nullopt);
        CHECK(after(text, AnchorKind::OpaqueRange, {at(2, 0), at(6, 0)}, command) ==
              Ends(at(6, 0), at(6, 0)));
        CHECK(after(text, AnchorKind::InlineWrapper, {at(2, 0), at(2, 0)}, command) ==
              Ends(at(7, 0), at(7, 0)));
    }
    // The start goes to where the deletion began, or with a row of the table.
    constexpr auto bookmark = AnchorKind::Bookmark;
    CHECK(after(u"{-x-}- {}- T(&{&c&}&) {z}", bookmark, {at(2, 0), at(6, 1)}, accept(ann())) ==
          Ends(at(6, 0), at(6, 1)));
    // {x}1 {}2 T3 row4 cell5 {b}6 row7 cell8 {c}9 {z}10
    CHECK(after(u"{} {}- T(&-{&b&}& / &{&c&}&) {z}", bookmark, {at(6, 0), at(9, 1)}, accept(ann())) ==
          Ends(at(9, 0), at(9, 1)));
    // {x}1 {}2 T3 row4 cell5 {b}6 T7 row8 cell9 {c}10 {z}11
    CHECK(after(u"{x} {}- T(&{&b&}&) T(&{&c&}&) {z}", bookmark, {at(2, 0), at(10, 1)}, accept(ann())) ==
          Ends(at(6, 0), at(10, 1)));
    // {x}1 {}2 T3 row4 cell5 {<1}6 T7 row8 cell9 {c}10 {}11 {=1>1}12. The first marker goes with the second,
    // so its paragraph is only empty after that.
    CHECK(after(u"{x} {}- T(&{<1}- T(&{&c&}&) {}&) {-=1->1}", bookmark, {at(2, 0), at(10, 1)},
                accept(ann())) == Ends(at(10, 0), at(10, 1)));
}

TEST_CASE("an anchor in text that is deleted goes to the same place with and without tracking") {
    for (const std::u16string_view text :
         {u"{a[b} {c} W({d]e}) {}", u"W({a[b}) {c} T({d]e}) {}", u"T({a[b}|{x}) {c} {d]e}",
          u"T({a[b}) T({c}) {d]e}", u"{a[b} T({x}) {c} W({d]e}) {}", u"{a[b} W({c} T({x}) {d]e}) {}",
          u"{a[b} W({c} T({d]e}) {}) {}", u"{a[b} W(T({x}) {c} {d]e}) {}", u"W(T({a[b}) T({x}) {c}) {d]e}",
          u"{[a} F({b} {c} T({d]e}) {}) {}", u"{x} {[a} W({b]c}) {}", u"T({x}) {[a} {b} W({c]d}) {}"}) {
        const Marked start = parse(text);
        for (const auto& [id, paragraph] : paragraphsOf(start.document))
            for (const std::size_t offset : {std::size_t{0}, paragraph->text.size()}) {
                Document document = start.document;
                const Position at{id, static_cast<std::uint32_t>(offset)};
                AnchorPayload payload;
                payload.xml = emptyOf<OpaqueXml>();
                document.anchors = ref(AnchorTable(
                    {AnchorRecord{{{9}, AnchorKind::OpaqueRange, at, at}, ref(std::move(payload))}}));
                const auto deleted = [&](bool isTracking) {
                    Editor editor(document);
                    REQUIRE(editor.setSelection(start.selection).ok());
                    editor.setTracking(isTracking);
                    REQUIRE(editor.run(deleteSelection(editor.context(), DeleteUnit::GraphemeAfter)).ok());
                    REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
                    return editor.document();
                };
                INFO(print(document, start.selection) << ", block " << id.value << " offset " << offset);
                CHECK(equalIgnoringBlockIds(deleted(true), deleted(false)));
            }
    }
}

} // namespace de::test::resolving
