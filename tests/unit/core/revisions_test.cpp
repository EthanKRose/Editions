#include "core/commands/revisions.h"

#include "core/commands/accept_changes.h"
#include "core/commands/format.h"
#include "core/commands/list.h"
#include "core/commands/text.h"
#include "support/commands.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Editing with tracking on: the table in SPEC 6.4, row by row. support/notation.h explains how the documents
// are written: +inserted by Ann+ &by Bo&, -deleted by Ann- @by Bo@.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::revision_commands {

using namespace std::chrono_literals;

namespace {

void checkAnn(std::u16string_view before, const Command& command, std::u16string_view after) {
    check(before, command, after, StoryKind::Body, u"Ann");
}
void checkBo(std::u16string_view before, const Command& command, std::u16string_view after) {
    check(before, command, after, StoryKind::Body, u"Bo");
}

Transaction backspace(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeBefore);
}
Transaction forward(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeAfter);
}
Transaction wordBefore(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::WordBefore);
}
Transaction wordAfter(const EditContext& context) { return deleteSelection(context, DeleteUnit::WordAfter); }
Transaction enter(const EditContext& context) { return splitParagraph(context); }
Command type(std::u16string text) {
    return [text = std::move(text)](const EditContext& context) { return insertText(context, text); };
}

Transaction makeBold(const EditContext& context) {
    return applyRunProps(context, RunPropsPatch().set(&RunProps::bold, true));
}
Transaction makeItalic(const EditContext& context) {
    return applyRunProps(context, RunPropsPatch().set(&RunProps::italic, true));
}
Transaction notBold(const EditContext& context) {
    return applyRunProps(context, RunPropsPatch().clear(&RunProps::bold));
}
Command align(std::optional<Alignment> value) {
    return [value](const EditContext& context) {
        return applyParagraphProps(context,
                                   value ? ParagraphPropsPatch().set(&ParagraphProps::alignment, *value)
                                         : ParagraphPropsPatch().clear(&ParagraphProps::alignment));
    };
}

// In the form that a printed document has.
std::string written(std::u16string_view text) { return print(parse(text)); }

// SPEC 6.5: what the keys do with tracking on, accepted, is what they do without it.
void checkAccepted(std::u16string_view before, const std::vector<Command>& keys) {
    const auto after = [&](bool isTracking) {
        const Marked start = parse(before);
        Editor editor(start.document);
        editor.setTracking(isTracking);
        editor.setAuthor(u"Ann");
        REQUIRE(editor.setSelection(start.selection).ok());
        for (const Command& key : keys)
            REQUIRE(editor.run(key(editor.context())).ok());
        Document document = editor.document();
        UNSCOPED_INFO((isTracking ? "tracked: " : "wanted:  ") << print(document, editor.selection()));
        acceptChanges(document);
        return document;
    };
    CHECK(equalIgnoringBlockIds(after(true), after(false)));
}

// An editor in which Ann tracks, with clocks that the test sets.
struct Session {
    explicit Session(std::u16string_view text)
        : editor(
              parse(text).document, [now = now] { return std::chrono::steady_clock::time_point(*now); },
              [now = now] {
                  return std::chrono::sys_days(std::chrono::year(2026) / 12 / 22) + 14h + 5min + *now;
              }) {
        editor.setTracking(true);
        editor.setAuthor(u"Ann");
        REQUIRE(editor.setSelection(parse(text).selection).ok());
    }

    void run(const Command& command) { REQUIRE(editor.run(command(editor.context())).ok()); }
    std::string text() const { return print(editor.document(), editor.selection()); }
    const Paragraph& paragraph(std::size_t index) const {
        return get<Paragraph>(body(editor.document()), index);
    }

    std::shared_ptr<std::chrono::seconds> now = std::make_shared<std::chrono::seconds>(9);
    Editor editor;
};

} // namespace

// --- Insert

TEST_CASE("tracked: new text is inserted by me, wherever it is") {
    checkAnn(u"{ab^c}", type(u"x"), u"{ab+x^+c}");
    checkAnn(u"{^}", type(u"xy"), u"{+xy^+}");
    checkBo(u"{ab^c}", type(u"x"), u"{ab&x^&c}");
    checkAnn(u"{&a^b&}", type(u"x"), u"{&a&+x^+&b&}");
    checkAnn(u"{@a^b@}", type(u"x"), u"{@a@+x^+@b@}");
    checkAnn(u"{-a^b-}", type(u"x"), u"{-a-+x^+-b-}");
    checkAnn(u"{&@a^b@&}", type(u"x"), u"{&@a@&+x^+&@b@&}");
    checkAnn(u"{+a^b+}", type(u"x"), u"{+ax^b+}");
    checkAnn(u"{*a^b*}", type(u"x"), u"{*a+x^+b*}");
    checkAnn(u"{\"*a^b*\"}", type(u"x"), u"{\"*a\"+x^+\"b*\"}"); // without the change of formatting
}

TEST_CASE("tracked: new text does not look like deleted text beside it") {
    checkAnn(u"{a-*b*-^c}", type(u"x"), u"{a-*b*-+x^+c}");
    checkAnn(u"{-*a*-^}", type(u"x"), u"{-*a*-+x^+}");
    checkAnn(u"{-_a_-^_b_}", type(u"x"), u"{-_a_-+x^+_b_}");
    checkAnn(u"{a-*b*-^}", enter, u"{a-*b*-}+ {^}"); // nor will text typed in the new paragraph
}

TEST_CASE("tracked: formatting chosen at a caret beside deleted text does not take its look") {
    Session s(u"{a-*b*-^c}");
    s.run(makeItalic);
    s.run(type(u"x"));
    CHECK(s.text() == written(u"{a-*b*-+$x$^+c}"));
}

// --- Delete

TEST_CASE("tracked: deleting marks text, and the caret goes on in the direction of the key") {
    checkAnn(u"{a[b]c}", backspace, u"{a^-b-c}");
    checkAnn(u"{a[b]c}", forward, u"{a-b-^c}");
    checkAnn(u"{ab^c}", backspace, u"{a^-b-c}");
    checkAnn(u"{ab^c}", forward, u"{ab-c-^}");
    checkAnn(u"{a^-b-c}", backspace, u"{^-ab-c}");
    checkAnn(u"{a-b-^c}", forward, u"{a-bc-^}");
    checkAnn(u"{one two^ three}", wordBefore, u"{one ^-two- three}");
    checkAnn(u"{one^ two three}", wordAfter, u"{one- two-^ three}");
    checkAnn(u"{a%^b}", backspace, u"{a^-%-b}");
}

TEST_CASE("tracked: what I inserted goes for real") {
    checkAnn(u"{a+b^+c}", backspace, u"{a^c}");
    checkAnn(u"{a+^b+c}", forward, u"{a^c}");
    checkAnn(u"{a+[b+c]}", backspace, u"{a^-c-}");
    checkAnn(u"{a+[b+c]}", forward, u"{a-c-^}");
    checkAnn(u"{a+@b@^+c}", backspace, u"{a^c}"); // also if Bo has deleted it
}

TEST_CASE("tracked: text that somebody else inserted is marked as well") {
    checkAnn(u"{a&b^&c}", backspace, u"{a^&-b-&c}");
    checkBo(u"{a+b^+c}", backspace, u"{a^+@b@+c}");
}

TEST_CASE("tracked: a key steps over text that is deleted already") {
    checkAnn(u"{a-bc^-d}", backspace, u"{a-b^c-d}");
    checkAnn(u"{a-^bc-d}", forward, u"{a-b^c-d}");
    checkAnn(u"{a@b^@c}", backspace, u"{a^@b@c}");
    checkAnn(u"{one -two ^-three}", wordBefore, u"{one ^-two -three}");
    checkAnn(u"{[a+b+&c&@d@]e}", forward, u"{-a-&-c-&@d@^e}");
}

TEST_CASE("tracked: deleting over paragraph ends marks them") {
    checkAnn(u"{a[b} {c]d}", backspace, u"{a^-b-}- {-c-d}");
    checkAnn(u"{a[b} {c]d}", forward, u"{a-b-}- {-c-^d}");
    checkAnn(u"{a[b} {} {c]d}", forward, u"{a-b-}- {}- {-c-^d}");
    checkAnn(u"{a[b}@ {c]d}", forward, u"{a-b-}@ {-c-^d}");
    checkAnn(u"{a[b}& {c]d}", forward, u"{a-b-}&- {-c-^d}");
    checkAnn(u"{a[b}S {c]d}S", forward, u"{a-b-}S- {-c-^d}S");
}

TEST_CASE("tracked: a paragraph end that I inserted goes for real") {
    checkAnn(u"{a[b}+ {c]d}", forward, u"{a-bc-^d}");
    checkAnn(u"{a}+ {^b}", backspace, u"{a^b}");
    checkAnn(u"{a^}+ {b}", forward, u"{a^b}");
    checkAnn(u"{a[b}+ {c} {d]e}", forward, u"{a-bc-}- {-d-^e}");
    checkAnn(u"c{+[a+}+ {b]c}", forward, u"{-b-^c}");                    // the first is empty then
    checkAnn(u"c{-a-}+ H{^b}", backspace, u"H{-a-^b}");                  // deleted text does not count
    checkAnn(u"{[a}+ T({b}) {c]}", forward, u"{-a-} T(-{-b-}-) {-c-^}"); // nothing to join with
}

TEST_CASE("tracked: a key at the edge of a paragraph") {
    checkAnn(u"{a} {^b}", backspace, u"{a^}- {b}");
    checkAnn(u"{a^} {b}", forward, u"{a}- {^b}");
    checkAnn(u"{a}- {^b}", backspace, u"{a^}- {b}");
    checkAnn(u"{a^}@ {b}", forward, u"{a}@ {^b}");
    checkAnn(u"{a}& {^b}", backspace, u"{a^}&- {b}");
    checkAnn(u"{a} T({b}|{^c}) {}", backspace, u"{a} T({b^}|{c}) {}");
    checkAnn(u"{a} W({^b})", backspace, u"{a^} W({b})");
}

TEST_CASE("tracked: a key in an empty paragraph beside a table or container marks its end") {
    checkAnn(u"T({a}) {^} {b}", backspace, u"T({a^}) {}- {b}");
    checkAnn(u"T({a}) {^}+ {b}", backspace, u"T({a^}) {b}");
    checkAnn(u"T({a}) {^-b-} {c}", backspace, u"T({a^}) {-b-}- {c}"); // as good as empty
    checkAnn(u"T({a}) {^}", backspace, u"T({a^}) {}");
    checkAnn(u"{^} T({a}) {}", forward, u"{}- T({^a}) {}");
    checkAnn(u"T({a}) {^} T({b}) {}", forward, u"T({a}) {} T({^b}) {}");
}

TEST_CASE("tracked: deleting backwards at the start of a list item changes its formatting") {
    checkAnn(u"n1{a} n1l2{^b}", backspace, u"n1{a} {^b}p");
    checkAnn(u"{a} L{^b}", backspace, u"{a} Ln0{^b}p");
}

TEST_CASE("tracked: deleting a whole table marks rows and contents, and rows I inserted go") {
    checkAnn(u"{a[b} T({c}|{d}) {e]f}", forward, u"{a-b-}- T(-{-c-}-|{-d-}-) {-e-^f}");
    checkAnn(u"{[a} T({b}/@{c}) {d]}", forward, u"{-a-}- T(-{-b-}- / @{-c-}-) {-d-^}");
    checkAnn(u"{[a} T(&{b}) {c]}", forward, u"{-a-}- T(&-{-b-}-) {-c-^}");
    checkAnn(u"{[a} T(+{b}/{c}) {d]}", forward, u"{-a-}- T(-{-c-}-) {-d-^}");
    checkAnn(u"{[a} T(+{b}) {c]}", forward, u"{-a-}- {-c-^}");
    checkAnn(u"{[a}+ T(+{b}) {c]}", forward, u"{-ac-^}"); // neighbours again
    checkAnn(u"{[a} T(T({b}) {c}) {d]}", forward, u"{-a-}- T(-T(-{-b-}-) {-c-}-) {-d-^}");
}

TEST_CASE("tracked: a table with an end of the selection inside keeps its rows") {
    checkAnn(u"{a[b} T({c}|{d]e}) {}", forward, u"{a-b-}- T({-c-}-|{-d-^e}) {}");
    checkAnn(u"T({a[b}/{c}) {d]e}", forward, u"T({a-b-}- / {-c-}-) {-d-^e}");
    checkAnn(u"T({[a}) {b]}", forward, u"T(-{-a-}-) {-b-^}"); // but this is the whole story
    checkAnn(u"T(+{[a}/{b}) {c]}", backspace, u"T(-{^-b-}-) {-c-}");
}

TEST_CASE("tracked: the last paragraph that is left between two tables is not marked") {
    checkAccepted(u"T({a}) {^} {} T({b}) {}", {forward, forward});
    checkAccepted(u"T({a}) {} {^} T({b}) {}", {backspace, backspace, backspace});
    checkAccepted(u"T({a}) {^} {} T({b}) {}", {forward, backspace});
    checkAnn(u"T({a}) {}- {^} T({b}) {}", forward, u"T({a}) {}- {} T({^b}) {}");
    checkAnn(u"T({a}) {^} {}- T({b}) {}", backspace, u"T({a^}) {} {}- T({b}) {}");
    // Whoever deleted the other one, and however the last one would be joined with it.
    checkAnn(u"T({a}) {}@ {^} T({b}) {}", forward, u"T({a}) {}@ {} T({^b}) {}");
    checkAnn(u"T({a}) {^} {}@ T({b}) {}", forward, u"T({a}) {} {^}@ T({b}) {}");
    checkAnn(u"T({a}) {} {^}@ T({b}) {}", backspace, u"T({a}) {^} {}@ T({b}) {}");
    checkAnn(u"T({a}) {^}+ {}- T({b}) {}", forward, u"T({a}) {}+ {^}- T({b}) {}");
    checkAnn(u"T({a}) {[x} {y} {z]}@ T({b}) {}", forward, u"T({a}) {-x-} {-y-}- {-z-^}@ T({b}) {}");
    // A table with all rows deleted is not there.
    checkAnn(u"T({a}) {[x} T({c}) {]}- T({b}) {}", forward, u"T({a}) {-x-} T(-{-c-}-) {^}- T({b}) {}");
    checkAnn(u"T({a}) {^} T(-{-c-}-) T({b}) {}", forward, u"T({a}) {} T(-{-^c-}-) T({b}) {}");
    checkAnn(u"T({a}) {^} T(-{-c-}-) {}", forward, u"T({a}) {}- T(-{-^c-}-) {}");
    // A range that ends inside the table takes it, as without tracking.
    checkAnn(u"T({a}) {[x} T({b]}- {c}) {}", forward, u"T({a}) {-x-}- T({-b-^}- {c}) {}");
    // With something else beside it, it goes.
    checkAnn(u"T({a}) {}- {^} W({b}) {}", forward, u"T({a}) {}- {}- W({^b}) {}");
    checkAnn(u"{a}- {^} T({b}) {}", forward, u"{a}- {}- T({^b}) {}");
}

TEST_CASE("field markers that go do not keep the look of a paragraph") {
    check(u"H{<1[a=1b} {c]d>1}", forward, u"{^d}"); // the first one is empty without its marker
    checkAccepted(u"H{<1[a=1b} {c]d>1}", {forward});
    checkAccepted(u"H{<1[a=1b} {c]d>1}", {type(u"x")});
    checkAccepted(u"H{<1[a=1b} {c]d>1}", {enter});
    check(u"H{<1[a} {c]=1d>1}", forward, u"H{<1^=1d>1}"); // here all of them stay
    checkAccepted(u"F({<1[a=1b} T({c]d>1}) {})", {forward});
}

TEST_CASE("tracked: field markers that go do not keep the look of a paragraph") {
    checkAnn(u"H{+<1[a=1b+}+ {c]d+>1+}", forward, u"{-c-^d}");
    // The last marker is somebody else's, so all are marked, and the first paragraph counts as empty.
    checkAnn(u"H{+<1[a=1b+}+ {c]d>1}", forward, u"{+-<1=1+c-^d->1-}");
}

TEST_CASE("tracked: containers and opaque blocks stay, and the text inside is marked") {
    checkAnn(u"{[a} W({b}) O {c]}", forward, u"{-a-}- W({-b-}-) O {-c-^}");
    checkAnn(u"{[a} F({b} {c}) {d]}", forward, u"{-a-}- F({-b-}- {-c-}-) {-d-^}");
}

TEST_CASE("tracked: a deleted field marker takes its partners along") {
    // Of a field that loses a marker with a row of mine nothing can stay, whoever inserted the others.
    checkAnn(u"{[a} T(+{&<1&}) {b]&=1&c>1}", forward, u"{-a-}- {-b-^c}");
    checkAnn(u"{<1a[=1]b>1}", forward, u"{-<1-a-=1-^b->1-}");
    checkAnn(u"{a<1} {[b=1]} {c>1d}", forward, u"{a-<1-} {-b=1-^} {c->1-d}");
    checkAnn(u"{+<1a[=1]b>1+}", forward, u"{+a^b+}");
    checkAnn(u"{&<1a[=1]b>1&}", forward, u"{&-<1-a-=1-^b->1-&}");
    checkAnn(u"{<1a^=1b>1}", backspace, u"{<1^-a-=1b>1}"); // one key leaves them alone
    checkAnn(u"{<1a=1^b>1}", backspace, u"{<1^-a-=1b>1}");
}

// --- Replace

TEST_CASE("tracked: text typed over a selection comes after the deleted text") {
    checkAnn(u"{a[b]c}", type(u"x"), u"{a-b-+x^+c}");
    checkAnn(u"{a[*b*]c}", type(u"x"), u"{a-*b*-+*x*^+c}");
    checkAnn(u"{a[b&c&]d}", type(u"x"), u"{a-b&c&-+x^+d}");
    checkAnn(u"{a[b+c+]d}", type(u"x"), u"{a-b-+x^+d}");
    checkAnn(u"{_a[b]c_}", type(u"x"), u"{_a-b-+x^+c_}");
    checkAnn(u"{x[_a]b_}", type(u"x"), u"{x-_a_-+x^+_b_}");       // not strictly inside the link
    checkAnn(u"{_<1[=1]>1_}", type(u"x"), u"{_-<1=1-+x^+->1-_}"); // inside it, though the field goes
    checkAnn(u"{a(b[c])d}", type(u"x"), u"{a(b-c-+x^+)d}");
    checkAnn(u"{a[b} {c]d}", type(u"x"), u"{a-b-}- {-c-+x^+d}");
    checkAnn(u"{*a*[} {]b}", type(u"x"), u"{*a*}- {+*x*^+b}");
}

TEST_CASE("tracked: text typed over text that I inserted takes its place") {
    checkAnn(u"{a+[b]+c}", type(u"x"), u"{a+x^+c}");
    checkAnn(u"{a+(b[c])+d}", type(u"x"), u"{a+(bx^)+d}");
    checkAnn(u"{a+([b])+c}", type(u"x"), u"{a+(x^)+c}");            // in the control
    checkAnn(u"{+[<1]+=1b>1}", type(u"x"), u"{+-<1-x^+-=1-b->1-}"); // but not of a field marker with others
}

TEST_CASE("tracked: text typed over an edge that no join crosses stays before it") {
    checkAnn(u"{a[b} T({c]d}) {}", type(u"x"), u"{a-b-+x^+} T({-c-d}) {}");
    checkAnn(u"{a[b} T({c]d}) {}", enter, u"{a-b-}+ {^} T({-c-d}) {}");
    checkAnn(u"{[b} T({c}|{d]e}) {}", type(u"x"), u"{-b-}- T({-c-+x^+}|{-d-e}) {}");
}

TEST_CASE("tracked: new text does not go into a paragraph whose end is deleted already") {
    // Its end goes when the deletion is accepted, and a new empty paragraph with it.
    checkAnn(u"{[a} F({b}- {c} W(T({d]e}) {}) {})", enter, u"{-a-}- F({-b-}- {-c-}+ {^} W(T({-d-e}) {}) {})");
    checkAnn(u"{[a} F({b}- {c} W(T({d]e}) {}) {})", type(u"x"),
             u"{-a-}- F({-b-}- {-c-+x^+} W(T({-d-e}) {}) {})");
}

TEST_CASE("tracked: an input method leaves no trail") {
    Session s(u"{a^b}");
    s.run(type(u"k"));
    const auto compose = [](std::uint32_t length, std::u16string text) {
        return [length, text = std::move(text)](const EditContext& context) {
            return insertText(context, text, TextRange{{{1}, 1}, {{1}, 1 + length}});
        };
    };
    s.run(compose(1, u"ka"));
    CHECK(s.text() == written(u"{a+ka^+b}"));
    s.run(compose(2, u"x"));
    CHECK(s.text() == written(u"{a+x^+b}"));
    s.run(compose(1, u""));
    CHECK(s.text() == written(u"{a^b}"));
    CHECK(s.editor.document() == parse(u"{ab}").document);
}

TEST_CASE("tracked: an input method replaces old text by the same rules") {
    const Command replace = [](const EditContext& context) {
        return insertText(context, u"x", TextRange{{{1}, 1}, {{1}, 2}});
    };
    checkAnn(u"{abc^}", replace, u"{a-b-+x^+c}");
}

// --- Enter

TEST_CASE("tracked: Enter inserts the end of the first half") {
    checkAnn(u"{a^b}", enter, u"{a}+ {^b}");
    checkAnn(u"c{a^b}S", enter, u"c{a}+ c{^b}S");
    checkAnn(u"{a^b}+", enter, u"{a}+ {^b}+");
    checkAnn(u"{a^b}@", enter, u"{a}+ {^b}@");
    checkAnn(u"c{a^b}q", enter, u"c{a}+q c{^b}q");
    checkAnn(u"{*a*^}", enter, u"{*a*}+ {^}b\"");
    checkAnn(u"{a(b^c)d}", enter, u"{a(b+~^+c)d}");
}

TEST_CASE("tracked: Enter at the end of a heading is one change with the style after it") {
    checkAnn(u"H{a^}", enter, u"H{a}+ N{^}p");
    checkAnn(u"H{a^-b-}", enter, u"H{a}+ N{^-b-}p");    // what is deleted does not count
    checkAnn(u"H{a^}@ {b}", enter, u"H{a}+ H{^}@ {b}"); // nor is a deleted end one
    checkAnn(u"H{a^<1-<2>2-} {>1}", enter, u"H{a}+ N{^<1-<2>2-}p {>1}");

    Session s(u"H{a^}");
    const Ref<ParagraphProps> heading = s.paragraph(0).props;
    s.run(enter);
    const Ref<RevisionInfo> info = notation::insertionOf(s.paragraph(0).mark.marks);
    CHECK(info->author == u"Ann");
    CHECK(s.paragraph(1).propsChange->info == info);
    CHECK(*s.paragraph(1).propsChange->old == *heading);

    *s.now += 5min;
    s.run(align(Alignment::Center)); // it stays one change
    CHECK(s.text() == written(u"H{a}+ Nc{^}p"));
    CHECK(s.paragraph(1).propsChange->info == info);
    CHECK(*s.paragraph(1).propsChange->old == *heading);

    s.editor.setAuthor(u"Bo");
    s.run(align(Alignment::End)); // but not by somebody else
    CHECK(s.paragraph(1).propsChange->info != info);
    CHECK(s.paragraph(1).propsChange->info->author == u"Bo");
    CHECK(*s.paragraph(1).propsChange->old == *heading);
}

TEST_CASE("tracked: Backspace takes Enter back with all it did") {
    for (const std::u16string_view text : {u"H{a^}", u"H{^}S", u"{a*b*^}", u"c{a^b}", u"c{^b}"}) {
        Session s(text);
        s.run(enter);
        CHECK(s.text() != written(text));
        s.run(backspace);
        CHECK(s.text() == written(text));
        CHECK(s.editor.document() == parse(text).document);
    }
}

TEST_CASE("tracked: Backspace takes Enter back with the older records of the paragraph") {
    for (const std::u16string_view text : {u"H{^}p", u"H{^}q", u"H{a^}p", u"Q{^}p", u"cH{^}p", u"H{^}b\"",
                                           u"H{^}b`", u"H{a^}b`", u"H{^}b`q", u"H{^}@b`q", u"H{-a-^}p"}) {
        Session s(text);
        s.run(enter);
        CHECK(s.text() != written(text));
        *s.now += 10s;
        s.run(backspace);
        CHECK(s.text() == written(text));
        CHECK(s.editor.document() == parse(text).document);
    }
}

TEST_CASE("tracked: Enter over a field marker splits behind the fields that end there") {
    checkAnn(u"{[<2]<3=3<1=2>2} {a=1>1>3}", enter, u"{-<2-<3=3}+ {^<1-=2>2-} {a=1>1>3}");
    checkAccepted(u"{[<2]<3=3<1=2>2} {a=1>1>3}", {enter});
}

TEST_CASE("tracked: Enter keeps an older record of the paragraph end where it changes that") {
    checkAnn(u"{a^b}b`", enter, u"{a}b+ {^b}b`");
    checkAnn(u"H{a^}b`", enter, u"H{a}b+` N{^}\"p"); // with one of Enter, although it looks as it once did
    checkAnn(u"{a^}b`", enter, u"{a}b+` {^}\"");
    Session s(u"H{a^}b`");
    s.run(enter);
    const auto oldLook = [&s](std::size_t index) { return s.paragraph(index).mark.marks->formatted->old; };
    CHECK(*oldLook(1) == *oldLook(0));

    // Over a selection the second half gets the properties of the first paragraph, here its own old ones.
    checkAnn(u"{a[b} H{c]d}p", enter, u"{a-b-}- H{-c-}+p {^d}p");
    Session over(u"{a[b} H{c]d}p");
    over.run(enter);
    over.run(backspace);
    CHECK(over.text() == written(u"{a-b-}- H{-c-^d}p"));
}

TEST_CASE("tracked: Backspace takes Enter back, but not what changed after it") {
    const Command heading = [](const EditContext& context) { return applyStyle(context, "Heading").value(); };
    // A heading that was in the style after it before: Enter changes that back, and has a record of it.
    Session s(u"N{^}");
    s.run(heading);
    const Document before = s.editor.document();
    CHECK(s.text() == written(u"H{^}p"));
    *s.now += 10s;
    s.run(enter);
    CHECK(s.text() == written(u"H{}+p N{^}p"));
    *s.now += 10s;
    const Document entered = s.editor.document();
    s.run(backspace);
    CHECK(s.editor.document() == before);

    REQUIRE(s.editor.undo());
    REQUIRE(s.editor.document() == entered);
    // Formatting it goes on with the change of Enter, so it is taken back with that, as without an older one.
    s.run(align(Alignment::Center));
    CHECK(s.text() == written(u"H{}+p Nc{^}p"));
    CHECK(s.paragraph(1).propsChange->info ==
          s.paragraph(0).mark.marks->inserted.value_or(ChangeMark{}).info);
    s.run(backspace);
    CHECK(s.editor.document() == before);
    Session plain(u"H{^}");
    for (const Command& command : {Command(enter), align(Alignment::Center), Command(backspace)})
        plain.run(command);
    CHECK(plain.text() == written(u"H{^}"));

    // But back in the old properties by hand there is nothing left of the change of Enter.
    REQUIRE(s.editor.undo());
    s.run(align(std::nullopt));
    CHECK(s.text() == written(u"H{}+p N{^}"));
    s.run(backspace);
    CHECK(s.text() == written(u"N{^}"));

    // If the first one becomes a heading only later, it gives way as without tracking.
    Session other(u"N{^}");
    other.run(enter);
    const Selection second = other.editor.selection();
    *other.now += 10s;
    REQUIRE(other.editor.setSelection({{other.paragraph(0).id, 0}, {other.paragraph(0).id, 0}}).ok());
    other.run(heading);
    REQUIRE(other.editor.setSelection(second).ok());
    other.run(backspace);
    CHECK(other.text() == written(u"N{^}"));
}

TEST_CASE("tracked: Backspace after Enter keeps a style that I gave back by hand") {
    const Command heading = [](const EditContext& context) { return applyStyle(context, "Heading").value(); };
    const Command normal = [](const EditContext& context) { return applyStyle(context, "Normal").value(); };
    // Enter changes nothing in the second paragraph: that it has no record is my own doing.
    Session s(u"N{^abc}");
    s.run(heading);
    *s.now += 10s;
    s.run(enter);
    CHECK(s.text() == written(u"H{}+p H{^abc}p"));
    *s.now += 10s;
    s.run(normal);
    CHECK(s.text() == written(u"H{}+p N{^abc}"));
    s.run(backspace);
    CHECK(s.text() == written(u"N{^abc}"));
    checkAccepted(u"N{^abc}", {heading, enter, normal, backspace});

    // The same for the look of the paragraph end.
    Session look(u"{*a^*}b` {}");
    look.run(enter);
    CHECK(look.text() == written(u"{*a*}b+` {^}b` {}"));
    REQUIRE(look.editor.setSelection({{look.paragraph(1).id, 0}, {look.paragraph(2).id, 0}}).ok());
    look.run(notBold);
    CHECK(look.text() == written(u"{*a*}b+` {[} {]}"));
    REQUIRE(look.editor.setSelection({{look.paragraph(0).id, 1}, {look.paragraph(0).id, 1}}).ok());
    look.run(forward);
    CHECK(look.text() == written(u"{*a*^} {}"));
}

TEST_CASE("tracked: Backspace takes Enter back whatever the clock says") {
    const Command heading = [](const EditContext& context) { return applyStyle(context, "Heading").value(); };
    Session s(u"N{^}");
    s.run(heading);
    const Document before = s.editor.document();
    *s.now -= 10s;
    s.run(enter);
    s.run(backspace);
    CHECK(s.text() == written(u"H{^}p"));
    CHECK(s.editor.document() == before);
}

TEST_CASE("tracked: taking back Enter gives the paragraph end the look from before it") {
    // My own paragraph end is formatted without a record, so its look is not that of the original one.
    Session s(u"{*a*^}");
    s.run(enter);
    CHECK(s.text() == written(u"{*a*}+ {^}b\""));
    REQUIRE(s.editor.setSelection({{s.paragraph(0).id, 0}, {s.paragraph(1).id, 0}}).ok());
    s.run(makeBold);
    CHECK(s.text() == written(u"{[*a*}b+ {]}b\""));
    s.run(forward);
    CHECK(s.text() == written(u"{-*a*-^}"));
}

TEST_CASE("tracked: Backspace takes Enter back with later formatting of the paragraph end") {
    // By the row Format of SPEC 6.4, that keeps the RevisionInfo of Enter, as for paragraph properties.
    Session s(u"H{^}b");
    const Document before = s.editor.document();
    s.run(enter);
    CHECK(s.text() == written(u"H{}b+ N{^}\"p"));
    *s.now += 10s;
    s.run(makeItalic);
    CHECK(s.paragraph(1).mark.marks->formatted->info ==
          s.paragraph(0).mark.marks->inserted.value_or(ChangeMark{}).info);
    s.run(backspace);
    CHECK(s.text() == written(u"H{^}b"));
    CHECK(s.editor.document() == before);

    // But not formatting by somebody else.
    REQUIRE(s.editor.undo());
    REQUIRE(s.editor.undo());
    s.editor.setAuthor(u"Bo");
    s.run(makeItalic);
    CHECK(s.paragraph(1).mark.marks->formatted->info->author == u"Bo");
}

TEST_CASE("tracked: Enter in an empty list item changes its formatting") {
    checkAnn(u"n1l1{^}", enter, u"n1l0{^}p");
    checkAnn(u"n1{^}", enter, u"{^}p");
    checkAnn(u"n1{-a-^}", enter, u"{-a-^}p");
}

TEST_CASE("tracked: Enter over a selection") {
    checkAnn(u"{a[b]c}", enter, u"{a-b-}+ {^c}");
    checkAnn(u"{a[b} {c]d}", enter, u"{a-b-}- {-c-}+ {^d}");
    checkAnn(u"c{a[b} H{c]d}", enter, u"c{a-b-}- H{-c-}+ c{^d}p"); // as without tracking
    checkAnn(u"{a([b]c)d}", enter, u"{a}+ {^(-b-c)d}");            // not inside the control
    checkAnn(u"{a(b[c<1]>1)d}", enter, u"{a(b-c<1>1-)}+ {^d}");    // where the caret is without all that
    checkAnn(u"{a(b[c]d)e}", enter, u"{a(b-c-+~^+d)e}");
}

// --- Format

TEST_CASE("tracked: formatting keeps the first old properties") {
    checkAnn(u"{a[b]c}", makeBold, u"{a\"*[b]*\"c}");
    checkAnn(u"{&[b]&}", makeBold, u"{&\"*[b]*\"&}");
    checkAnn(u"{@[b]@}", makeBold, u"{@\"*[b]*\"@}");
    checkAnn(u"{`$[b]$`}", makeBold, u"{\"*$[b]*$\"}");
    checkAnn(u"{[*b*]}", makeBold, u"{*[b]*}");
    checkAnn(u"{[a} {b]}", makeBold, u"{\"*[a*\"}b\" {\"*b]*\"}");
    checkAnn(u"{^}", makeBold, u"{^}b\"");

    Session s(u"{[$a$]}");
    s.run(makeBold);
    CHECK(s.paragraph(0).runs.front().marks->formatted->old->italic == true);
    CHECK_FALSE(s.paragraph(0).runs.front().marks->formatted->old->bold.has_value());
    CHECK(s.paragraph(0).runs.front().marks->formatted->info->author == u"Ann");
}

TEST_CASE("tracked: formatting back to what it was drops the record") {
    checkAnn(u"{\"*[b]*\"}", notBold, u"{[b]}");
    checkAnn(u"{`*[b]*`}", notBold, u"{[b]}");
    checkAnn(u"{&`*[b]*`&}", notBold, u"{&[b]&}");
    checkAnn(u"{^}b\"", notBold, u"{^}");
    checkAnn(u"c{a^}p", align({}), u"{a^}");
    checkAnn(u"c{a^}q", align({}), u"{a^}");
}

TEST_CASE("tracked: what I inserted is formatted directly") {
    checkAnn(u"{+a[b]+}", makeBold, u"{+a*[b]*+}");
    checkAnn(u"{+`*[a]*`+}", notBold, u"{+[a]+}"); // Bo's record goes if nothing is left of the change
    checkAnn(u"{+`*[a]*`+}", makeItalic, u"{+`*$[a]$*`+}");
    checkAnn(u"{[a}+ {b]}", makeBold, u"{\"*[a*\"}b+ {\"*b]*\"}");
}

TEST_CASE("tracked: paragraph formatting, styles and lists") {
    checkAnn(u"{a^}", align(Alignment::Center), u"c{a^}p");
    checkAnn(u"{a^}q", align(Alignment::Center), u"c{a^}p");
    checkAnn(u"{a^}+ {b}", align(Alignment::Center), u"c{a^}+p {b}"); // its text may stay
    checkAnn(
        u"c{a^}", [](const EditContext& context) { return applyStyle(context, "Heading").value(); },
        u"H{a^}p");
    checkAnn(
        u"{a[b]}", [](const EditContext& context) { return applyStyle(context, "Strong").value(); },
        u"{a\"[b]\"}");
    checkAnn(
        u"{a^}", [](const EditContext& context) { return setList(context, NumId{2}).value(); }, u"n2l0{a^}p");
    checkAnn(
        u"n1l1{a^}", [](const EditContext& context) { return changeListLevel(context, 1); }, u"n1l2{a^}p");

    Session s(u"{[a} {b]}");
    s.run([](const EditContext& context) { return startList(context, ListKind::Numbered); });
    CHECK(s.text() == written(u"n3l0{[a}p n3l0{b]}p"));
    CHECK(s.paragraph(0).propsChange->info == s.paragraph(1).propsChange->info); // one action
    CHECK(s.editor.document().numbering->findInstance(NumId{3}));
}

// --- Who and when

TEST_CASE("dates of tracked changes are in UTC, in the form of the file format") {
    using namespace std::chrono;
    CHECK(revisionDate(sys_days(year(2026) / 12 / 22) + 14h + 5min + 9s + 700ms) == "2026-12-22T14:05:09Z");
    CHECK(revisionDate(sys_days(year(2027) / 1 / 2)) == "2027-01-02T00:00:00Z");
    CHECK(revisionDate(sys_days(year(1969) / 12 / 31) + 23h + 59min + 58s + 300ms) == "1969-12-31T23:59:58Z");
}

TEST_CASE("one action has one RevisionInfo") {
    Session s(u"{a[b} T({c}) {d]e}");
    s.run(type(u"x"));
    const Ref<RevisionInfo> info = notation::deletionOf(s.paragraph(0).mark.marks);
    CHECK(*info == RevisionInfo{u"Ann", "2026-12-22T14:05:09Z"});
    CHECK(notation::deletionOf(s.paragraph(0).runs.back().marks) == info);
    const Table& table = get<Table>(body(s.editor.document()), 1);
    CHECK(notation::deletionOf(table.rows.front()->marks) == info);
    REQUIRE(s.paragraph(2).runs.size() == 3);
    CHECK(notation::insertionOf(s.paragraph(2).runs[1].marks) == info);
}

TEST_CASE("tracked typing makes one run a minute, and one step to undo") {
    Session s(u"{a^b}");
    for (const char16_t unit : std::u16string_view(u"word")) {
        s.run(type(std::u16string(1, unit)));
        *s.now += 1s;
    }
    // Keys within a second of each other are one step; the clock of these is the same.
    CHECK(s.paragraph(0).runs.size() == 3);
    s.run(backspace);
    s.run(type(u"k"));
    CHECK(s.text() == written(u"{a+work^+b}"));
    CHECK(s.paragraph(0).runs.size() == 3);

    *s.now += 1min;
    s.run(type(u"s"));
    CHECK(s.paragraph(0).runs.size() == 4);
}

TEST_CASE("typing is not merged across a switch of tracking") {
    Session s(u"{^}");
    s.run(type(u"a"));
    s.editor.setTracking(false);
    s.run(type(u"b"));
    s.editor.setTracking(true);
    s.run(type(u"c"));
    CHECK(s.text() == written(u"{+a+b+c^+}"));
    for (const std::u16string_view left : {u"{+a+b^}", u"{+a^+}", u"{^}"}) {
        REQUIRE(s.editor.undo());
        CHECK(s.text() == written(left));
    }
}

TEST_CASE("typing of two authors is not one step to undo") {
    Session s(u"{^}");
    s.run(type(u"a"));
    s.editor.setAuthor(u"Bo");
    s.run(type(u"b"));
    CHECK(s.text() == written(u"{+a+&b^&}"));
    REQUIRE(s.editor.undo());
    CHECK(s.text() == written(u"{+a^+}"));
}

TEST_CASE("tracked typing over the end of a minute is still one step to undo") {
    auto now = std::chrono::sys_days(std::chrono::year(2026) / 12 / 22) + 14h + 5min + 58s + 0ms;
    const auto wallClock = [&now] { return now; };
    Editor editor(
        parse(u"{[a]b}").document,
        [&now] { return std::chrono::steady_clock::time_point(now.time_since_epoch()); }, wallClock);
    REQUIRE(editor.setSelection(parse(u"{[a]b}").selection).ok());
    editor.setTracking(true);
    editor.setAuthor(u"Ann");
    for (const char16_t unit : std::u16string_view(u"words")) {
        REQUIRE(editor.run(insertText(editor.context(), std::u16string(1, unit))).ok());
        now += 700ms;
    }
    CHECK(print(editor.document(), editor.selection()) == written(u"{-a-+words^+b}"));
    const Document typed = editor.document();
    CHECK(get<Paragraph>(body(typed), 0).runs.size() == 4); // deleted, two minutes, and the rest
    REQUIRE(editor.undo());
    CHECK(editor.document() == parse(u"{ab}").document);
    CHECK_FALSE(editor.undo());
    REQUIRE(editor.redo());
    CHECK(editor.document() == typed);
}

// How many steps it takes to delete the selection. Checks that they can be undone.
std::size_t stepsToDelete(std::u16string_view text) {
    Session s(text);
    const Document before = s.editor.document();
    const Transaction transaction = forward(s.editor.context());
    REQUIRE(s.editor.run(transaction).ok());
    REQUIRE(s.editor.undo());
    CHECK(s.editor.document() == before);
    return transaction.steps.size();
}

TEST_CASE("tracked: the steps of a deletion do not grow with the rows or runs") {
    // Each step copies the row list or the paragraph, so one per row or run takes seconds for some thousands.
    const auto repeated = [](std::u16string_view first, std::u16string_view each, int count,
                             std::u16string_view last) {
        std::u16string result(first);
        for (int i = 0; i < count; ++i)
            result += each;
        return result.append(last);
    };
    for (const std::u16string_view row :
         {u" / {one}|{two}", u" / {o+n+e}|T({&two&}) {}", u" / {}|W({-x-}- {y}) {}",
          u" / &{&x&}+ {+y+}+ {z}&", u" / {}|T({x} / +{+y+}+) {z}", u" / {}|{x}+ T(+{y}+) {z}",
          u" / {}|W({x}+ {y}) {}"}) {
        const auto table = [&](int count) { return repeated(u"{[a} T({x}|{y}", row, count, u") {b]}"); };
        CHECK(stepsToDelete(table(40)) == stepsToDelete(table(1)));
    }
    // From inside one cell to inside another one, so that no row goes.
    for (const std::u16string_view row : {u" / {one}|{two}", u" / {o+n+e}|{x}+ {y}", u" / {}|T({x}) {}"}) {
        const auto table = [&](int count) {
            return repeated(u"T({x[x}|{y}", row, count, u" / {b]b}|{}) {}");
        };
        CHECK(stepsToDelete(table(40)) == stepsToDelete(table(1)));
    }
    const auto runs = [&](int count) { return repeated(u"{[", u"ab+cd+&ef&", count, u"]}"); };
    CHECK(stepsToDelete(runs(40)) == stepsToDelete(runs(1)));
}

TEST_CASE("tracked: deleting what is deleted already changes nothing") {
    Session s(u"{a[}- T(-{-b-}-|{-c-}- T(-{}-) {}-) {]d}");
    const Transaction transaction = forward(s.editor.context());
    CHECK(transaction.steps.empty());
    const Position behind{s.paragraph(2).id, 0};
    CHECK(transaction.selectionAfter == Selection{behind, behind});
}

TEST_CASE("tracked: rows that I inserted go with the tables in them") {
    checkAnn(u"{[a} T(+T(+{x} / {y}) {} / {c}) {b]}", forward, u"{-a-}- T(-{-c-}-) {-b-^}");
    checkAnn(u"{[a} T(T(+{x} / {y}) {}) {b]}", forward, u"{-a-}- T(-T(-{-y-}-) {}-) {-b-^}");
}

TEST_CASE("tracked: anchors keep their place in text of mine and others") {
    checkAnn(u"{[a+b+(c+d+)e+f+g]}", forward, u"{-a(c)eg-^}");
    checkAnn(u"{[a+b+c+(d)+e+f+g]}", forward, u"{-aceg-^}"); // nothing is left in it
    checkAnn(u"{[a+b+c(+d+e+f+g)+h+i]}", forward, u"{-ac(eg)i-^}");
    checkAnn(u"{[a} T({b+c+(d+e+)f+g+h}|{+i+(j)}) {k]}", forward, u"{-a-}- T(-{-b(d)fh-}-|{(-j-)}-) {-k-^}");
}

TEST_CASE("tracked changes leave anchors alone") {
    checkAnn(u"{a([bc])d}", forward, u"{a(-bc-^)d}");
    checkAnn(u"{a([b)c]d}", forward, u"{a(-b)c-^d}");
}

} // namespace de::test::revision_commands
