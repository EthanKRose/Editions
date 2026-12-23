#include "core/base/document_limits.h"
#include "core/commands/slice.h"
#include "core/commands/text.h"
#include "support/commands.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

// Text without formatting, from and for other programs. support/notation.h explains the documents.

namespace de::test::plain_text {

namespace {

Command paste(std::u16string_view text) {
    return [text = std::u16string(text)](const EditContext& context) {
        const Result<Transaction> result = pasteText(context, text);
        REQUIRE(result.ok());
        return result.value();
    };
}

std::u16string copied(const Marked& marked) {
    return plainText(copySlice(marked.document, marked.selection));
}

} // namespace

TEST_CASE("pasted text goes into the paragraph, and its lines become paragraphs like that") {
    check(u"{a^b}", paste(u"xy"), u"{axy^b}");
    check(u"{a^b}", paste(u"x\ny"), u"{ax} {y^b}");
    check(u"{a^b}", paste(u"x\n"), u"{ax} {^b}");
    check(u"{a^b}", paste(u"\n\nx"), u"{a} {} {x^b}");
    check(u"c{a^} {b}", paste(u"x\ny"), u"c{ax} c{y^} {b}");
    check(u"n1{a^b}S {c}", paste(u"x\ny"), u"n1{ax} n1{y^b}S {c}");
    check(u"H{^}", paste(u"x\ny"), u"H{x} H{y^}");
    check(u"{a^b}", paste(u""), u"{a^b}");
}

TEST_CASE("pasted text takes the place of the selection and has its look") {
    check(u"{a[b} {c]d}", paste(u"x"), u"{ax^d}");
    check(u"{a[b} {c} {d]e}", paste(u"x\ny"), u"{ax} {y^e}");
    check(u"{a*[b]*c}", paste(u"x"), u"{a*x^*c}");
    check(u"{*a^*}", paste(u"x\ny"), u"{*ax*}b {*y^*}");
}

TEST_CASE("inside a content control the lines stay in one paragraph") {
    check(u"{a(b^c)d}", paste(u"x\ny"), u"{a(bx~y^c)d}");
}

TEST_CASE("tracked, pasted text is marked") {
    check(u"{a^b}", paste(u"x"), u"{a+x^+b}", StoryKind::Body, u"Ann");
    check(u"{a^b}", paste(u"x\ny"), u"{a+x+}+ {+y^+b}", StoryKind::Body, u"Ann");
}

TEST_CASE("all kinds of line ends") {
    for (const std::u16string_view end : {u"\n", u"\r", u"\r\n", u"\u2029", u"\u0085", u"\f"})
        check(u"{^}", paste(u"a" + std::u16string(end) + u"b"), u"{a} {b^}");
    check(u"{^}", paste(u"a\n\r\r\nb"), u"{a} {} {} {b^}");
    for (const std::u16string_view end : {u"\v", u"\u2028"}) // of a line within a paragraph
        check(u"{^}", paste(u"a" + std::u16string(end) + u"b"), u"{a~b^}");
}

TEST_CASE("characters that no document may hold are replaced") {
    using namespace std::string_literals;
    const std::u16string lone{u'\xD800', u'a', u'\xDC00', u'\xFFFC', u'\xFFFF'};
    for (const std::u16string_view before : {u"", u"x\n"}) {
        Editor editor(doc(p()));
        const Result<Transaction> pasted =
            pasteText(editor.context(), std::u16string(before) + u"\0\u0007\t\u001B"s + lone);
        REQUIRE(pasted.ok());
        REQUIRE(editor.run(pasted.value()).ok());
        const BlockList& all = body(editor.document());
        CHECK(get<Paragraph>(all, all.size() - 1).text == u"\uFFFD\uFFFD\t\uFFFD\uFFFDa\uFFFD\uFFFD\uFFFD");
    }
}

TEST_CASE("a paste is an undo step of its own") {
    Editor editor(doc(p()));
    const auto run = [&editor](const Transaction& transaction) { REQUIRE(editor.run(transaction).ok()); };
    run(insertText(editor.context(), u"a"));
    run(pasteText(editor.context(), u"b").value());
    CHECK(editor.undoLabel() == UndoLabel::Paste);
    run(insertText(editor.context(), u"c"));
    REQUIRE(editor.undo());
    REQUIRE(editor.undo());
    CHECK(get<Paragraph>(body(editor.document()), 0).text == u"a");
}

TEST_CASE("text beyond the limits is refused with a reason") {
    constexpr DocumentLimits limits;
    Editor editor(doc(p()));
    const std::u16string line(limits.pastedParagraph, u'a');
    std::u16string most;
    while (most.size() + line.size() < limits.pastedText)
        most += line + u"\n";
    most.resize(limits.pastedText, u'b');
    const std::u16string lines(limits.pastedParagraphs, u'\n');
    for (const std::u16string& text :
         {most + u"b", line + u"a", u"x\n" + line + u"a\n", line + u"\u2028", lines + u"b", lines + u"\n"}) {
        const Result<Transaction> result = pasteText(editor.context(), text);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == ErrorCode::LimitExceeded);
        CHECK(result.error().message.starts_with("the text"));
    }
    // The last line end begins no paragraph.
    for (const std::u16string& text : {most, line, u"x\n" + line + u"\r\n", lines, lines.substr(1) + u"\r\n"})
        CHECK(pasteText(editor.context(), text).ok());
}

TEST_CASE("the plain text of a slice") {
    CHECK(copied(parse(u"{a[bc]d}")) == u"bc");
    CHECK(copied(parse(u"{a[b} {} {c]d}")) == u"b\n\nc");
    CHECK(copied(parse(u"{a[b} {]c}")) == u"b\n");
    CHECK(copied(parse(u"{[a~b*c*]}")) == u"a\nbc");
    CHECK(copied(parse(u"{[a} T({b}|{c} {d} / {e}|{f}) {g]}")) == u"a\nb\tc\nd\ne\tf\ng");
    CHECK(copied(parse(u"{[a} W({b}) {c]}")) == u"a\nb\nc");
    CHECK(copied(parse(u"{a^b}")).empty());
    CHECK(plainText(Slice()).empty());
}

TEST_CASE("the plain text of objects") {
    // Fields give their saved result, and a page break ends a line; pictures and notes have no text.
    CHECK(copied(parse(u"{[a%b#c<1d=1e>1f]}")) == u"a\nbcdef");
    Field inner, outer;
    inner.cached = slice({r(u"in")});
    outer.cached = slice({r(u"x"), obj(inner), r(u"y")});
    const Document document = doc(p({r(u"a"), obj(outer), obj(Image()), r(u"b")}));
    CHECK(plainText(copySlice(document, {{{1}, 0}, {{1}, 4}})) == u"axinyb");
}

} // namespace de::test::plain_text
