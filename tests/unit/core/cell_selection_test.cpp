#include "core/commands/draft.h"
#include "core/commands/format.h"
#include "core/commands/resolve_revisions.h"
#include "core/commands/slice.h"
#include "core/commands/tables.h"
#include "core/commands/text.h"
#include "support/commands.h"
#include "support/slices.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

// A selection over several cells of a table means whole cells, those that
// layout shows as selected (SPEC 5.5).

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::cell_selection {

namespace {

Transaction backspace(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeBefore);
}
Transaction forward(const EditContext& context) {
    return deleteSelection(context, DeleteUnit::GraphemeAfter);
}
Command type(std::u16string text) {
    return [text = std::move(text)](const EditContext& context) { return insertText(context, text); };
}
Transaction makeBold(const EditContext& context) {
    return applyRunProps(context, RunPropsPatch().set(&RunProps::bold, true));
}
Transaction center(const EditContext& context) {
    return applyParagraphProps(context,
                               ParagraphPropsPatch().set(&ParagraphProps::alignment, Alignment::Center));
}
Command paste(std::u16string_view source) {
    return [source = parse(source)](const EditContext& context) {
        return pasteSlice(context, copySlice(source.document, source.selection)).value();
    };
}

// With tracking on: that it gives `marked`, and that accepting this gives what
// the command does without.
void checkTracked(std::u16string_view before, const Command& command, std::u16string_view marked) {
    check(before, command, marked, StoryKind::Body, u"Ann");
    const Marked start = parse(before);
    const auto resultOf = [&](bool isTracking) {
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(isTracking);
        editor.setAuthor(u"Ann");
        REQUIRE(editor.run(command(editor.context())).ok());
        const Document edited = editor.document();
        REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Reject)).ok());
        if (isTracking) {
            CHECK(print(editor.document(), {}) == print(start.document, {}));
            REQUIRE(editor.undo());
            REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
            return print(editor.document(), {});
        }
        return print(edited, {});
    };
    CHECK(resultOf(true) == resultOf(false));
}

// The second and the third column of two rows, from corner to corner in all
// directions.
constexpr std::u16string_view corners[]{u"{x} T({a}|{b[b}|{cc} / {d}|{ee}|{f]f} / {g}|{h}|{i}) {y}",
                                        u"{x} T({a}|{b]b}|{cc} / {d}|{ee}|{f[f} / {g}|{h}|{i}) {y}",
                                        u"{x} T({a}|{bb}|{c[c} / {d}|{e]e}|{ff} / {g}|{h}|{i}) {y}",
                                        u"{x} T({a}|{bb}|{c]c} / {d}|{e[e}|{ff} / {g}|{h}|{i}) {y}"};

// Two rows, of which the first cell or another one in this column goes over
// both.
Document withMerge(const Document& document, std::size_t column) {
    Table table = get<Table>(body(document), 0);
    for (std::size_t i = 0; i < 2; ++i) {
        Row row = *table.rows.at(i);
        Cell cell = *row.cells.at(column);
        cell.props =
            ref(only(&CellProps::verticalMerge, i == 0 ? VerticalMerge::Start : VerticalMerge::Continue));
        row.cells.at(column) = ref(cell);
        table.rows.at(i) = ref(row);
    }
    return withBody(document, body(document).replace(0, ref(table)));
}

} // namespace

TEST_CASE("deleting a selection over cells empties whole cells") {
    for (const std::u16string_view start : corners)
        for (const Command& command : std::initializer_list<Command>{backspace, forward, type(u"")})
            check(start, command, u"{x} T({a}|{^}|{} / {d}|{}|{} / {g}|{h}|{i}) {y}");
    check(u"T({a[} H{b}|T({x}|{z}) c{y]}|{k}) {}", backspace, u"T(H{^}|c{}|{k}) {}");
    check(u"T({[}|{a}|{]}) {}", backspace, u"T({^}|{}|{}) {}");
    check(u"T({a}|T({b[b}|{c]c}|{d}) {e}) {}", backspace, u"T({a}|T({^}|{}|{d}) {e}) {}");
    check(u"T({a[b} {c]d}|{e}) {}", backspace,
          u"T({a^d}|{e}) {}"); // in one cell it is a text selection
}

TEST_CASE("new content in the place of cells comes into the first one") {
    for (const std::u16string_view start : corners) {
        check(start, type(u"new"), u"{x} T({a}|{new^}|{} / {d}|{}|{} / {g}|{h}|{i}) {y}");
        check(
            start, [](const EditContext& context) { return splitParagraph(context); },
            u"{x} T({a}|{} {^}|{} / {d}|{}|{} / {g}|{h}|{i}) {y}");
        check(start, paste(u"{[p} {q]}"), u"{x} T({a}|{p} {q^}|{} / {d}|{}|{} / {g}|{h}|{i}) {y}");
        check(
            start, [](const EditContext& context) { return pasteText(context, u"p\nq").value(); },
            u"{x} T({a}|{p} {q^}|{} / {d}|{}|{} / {g}|{h}|{i}) {y}");
        check(
            start, [](const EditContext& context) { return insertTable(context, 1, 1).value(); },
            u"{x} T({a}|T({^}) {}|{} / {d}|{}|{} / {g}|{h}|{i}) {y}");
    }
    check(u"T({*[a*b}|{c]}) {}", type(u"x"),
          u"T({*x*^}|{}) {}"); // looks like the first character
    check(
        u"T(n1{[a}|{c]}) {}", [](const EditContext& context) { return splitParagraph(context); },
        u"T(n1{} n1{^}|{}) {}");
    check(u"T({a[}|{b]}) {}", paste(u"{^}"),
          u"T({a[}|{b]}) {}"); // nothing to paste
}

TEST_CASE("a paste over cells gives no hidden bookmark the name of one that it "
          "takes away") {
    const Marked source = parse(u"{[x]}");
    const Slice slice =
        copySlice(withBookmark(source.document, 1, {{1}, 0}, {{1}, 1}, u"_Ref1"), source.selection);
    const Marked start = parse(u"T({[a}|{]b}) {}");
    Editor editor(start.document);
    std::u16string old;
    for (int i = 0; i < 2; ++i) {
        REQUIRE(editor.setSelection(start.selection).ok());
        REQUIRE(editor.run(pasteSlice(editor.context(), slice).value()).ok());
        REQUIRE(editor.document().anchors->size() == 1);
        const std::u16string name = editor.document().anchors->payload(0)->name;
        CHECK(name != old);
        old = name;
    }
}

TEST_CASE("tracked: the text of selected cells is marked as deleted") {
    checkTracked(corners[0], backspace, u"{x} T({a}|{^-bb-}|{-cc-} / {d}|{-ee-}|{-ff-} / {g}|{h}|{i}) {y}");
    checkTracked(corners[2], forward, u"{x} T({a}|{-bb-^}|{-cc-} / {d}|{-ee-}|{-ff-} / {g}|{h}|{i}) {y}");
    checkTracked(corners[2], type(u"n"),
                 u"{x} T({a}|{-bb-+n+^}|{-cc-} / {d}|{-ee-}|{-ff-} / {g}|{h}|{i}) {y}");
    // A whole paragraph brings its look into what is empty without tracking.
    checkTracked(u"T({[a} {b}|{c]}) {}", paste(u"H{[x]}"), u"T({-a-}- H{-b-+x^+}p|{-c-}) {}");
    checkTracked(u"T({a[} {b}|T({x}) {y]}|{k}) {}", backspace, u"T({^-a-}- {-b-}|T(-{-x-}-) {-y-}|{k}) {}");
}

TEST_CASE("text of an input method in the place of cells takes away these cells only") {
    const auto compose = [](bool isWider) {
        return [isWider](const EditContext& context) {
            auto [from, to] = context.selection;
            if (from.block.value > to.block.value)
                std::swap(from, to);
            if (isWider) {
                from.offset = 0;
                to.offset =
                    static_cast<std::uint32_t>(findParagraph(context.document, to.block)->text.size());
            }
            return insertComposed(context, u"n", TextRange{from, to});
        };
    };
    for (const bool isWider : {false, true})
        for (const std::u16string_view start : corners) {
            check(start, compose(isWider), u"{x} T({a}|{n^}|{} / {d}|{}|{} / {g}|{h}|{i}) {y}");
            checkTracked(start, compose(isWider),
                         u"{x} T({a}|{-bb-+n+^}|{-cc-} / {d}|{-ee-}|{-ff-} / {g}|{h}|{i}) {y}");
        }
}

TEST_CASE("typing over cells and on is one undo step") {
    for (const bool isTracking : {false, true}) {
        const Marked start = parse(corners[0]);
        Editor editor(start.document, [] { return std::chrono::steady_clock::time_point(); });
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(isTracking);
        for (const char16_t* key : {u"n", u"e", u"w"})
            REQUIRE(editor.run(insertText(editor.context(), key)).ok());
        const std::string typed = print(editor.document(), editor.selection());
        REQUIRE(editor.undo());
        CHECK(print(editor.document(), editor.selection()) == print(start));
        CHECK_FALSE(editor.undo());
        REQUIRE(editor.redo());
        CHECK(print(editor.document(), editor.selection()) == typed);
    }
}

TEST_CASE("formatting a selection over cells is for these cells") {
    for (const std::u16string_view start : corners) {
        const auto lookAfter = [&](const Command& command) {
            const Marked marked = parse(start);
            Editor editor(marked.document);
            REQUIRE(editor.setSelection(marked.selection).ok());
            CHECK_FALSE(lookOf(editor.context()).bold);
            REQUIRE(editor.run(command(editor.context())).ok());
            CHECK(editor.selection() == marked.selection);
            CHECK(lookOf(editor.context()).bold == (textLookOf(editor.context()).text.bold == true));
            CHECK((lookOf(editor.context()).alignment == Alignment::Center) ==
                  (textLookOf(editor.context()).paragraph.alignment == Alignment::Center));
            return std::pair(lookOf(editor.context()).bold, print(editor.document(), {}));
        };
        CHECK(lookAfter(makeBold) ==
              std::pair(true, print(parse(u"{x} T({a}|{*bb*}b|{*cc*}b / {d}|{*ee*}b|{*ff*}b / "
                                          u"{g}|{h}|{i}) {y}")
                                        .document,
                                    {})));
        CHECK(lookAfter(center).second ==
              print(parse(u"{x} T({a}|c{bb}|c{cc} / {d}|c{ee}|c{ff} / {g}|{h}|{i}) {y}").document, {}));
    }
}

TEST_CASE("the look of a selection over cells is that of these cells") {
    // The text between the ends, in reading order, is another one: {d} is in it, and {bb} and {ff} need not.
    const auto isBold = [](std::u16string_view text) {
        const Marked start = parse(text);
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        const bool result = lookOf(editor.context()).bold;
        CHECK((textLookOf(editor.context()).text.bold == true) == result);
        return result;
    };
    CHECK(isBold(u"T({a}|{*b[b*}|{*cc*} / {d}|{*ee*}|{*f]f*}) {}"));
    CHECK_FALSE(isBold(u"T({a}|{bb}|{*c[c*} / {*d*}|{*e]e*}|{*ff*}) {}"));
    CHECK_FALSE(isBold(u"T({a}|{*b*b[}|{*cc*} / {d}|{*ee*}|{*f]f*}) {}"));
}

TEST_CASE("copying a selection over cells takes these cells") {
    for (const std::u16string_view start : corners) {
        const Marked marked = parse(start);
        const Slice slice = copySlice(marked.document, marked.selection);
        CHECK(print(slice.content, {}) == print(parse(u"T({bb}|{cc} / {ee}|{ff})").document, {}));
        CHECK_FALSE(slice.openEnd);
    }
    // The middle one of the field's markers is in the column beside them.
    const Marked field = parse(u"T({<1[a}|{x} / {b}|{=1} / {c>1]}|{y}) {}");
    CHECK(print(copySlice(field.document, field.selection).content, {}) ==
          print(parse(u"T({a} / {b} / {c})").document, {}));
    const Slice named = copySlice(withBookmark(field.document, 1, {field.selection.anchor.block, 1},
                                               {field.selection.anchor.block, 2}, u"a"),
                                  field.selection);
    REQUIRE(named.content.anchors->size() == 1);
    CHECK(named.content.anchors->anchors()[0].start.offset == 0);
    CHECK(named.content.anchors->anchors()[0].end.offset == 1);
}

TEST_CASE("a merged cell counts as a whole, and what it hides stays") {
    const auto resultOf = [](std::u16string_view text, std::size_t column, const Command& command) {
        const Marked start = parse(text);
        Editor editor(withMerge(start.document, column));
        REQUIRE(editor.setSelection(start.selection).ok());
        REQUIRE(editor.run(command(editor.context())).ok());
        CHECK(validate(editor.document()).empty());
        return print(editor.document(), editor.selection());
    };
    // One end is in the part that does not show.
    constexpr std::u16string_view inside = u"T({a}|{b}|{c} / {hid[den}|{d]}|{e}) {}";
    CHECK(resultOf(inside, 0, backspace) == print(parse(u"T({^}|{}|{c} / {hidden}|{}|{e}) {}")));
    CHECK(resultOf(inside, 0, type(u"x")) == print(parse(u"T({x^}|{}|{c} / {hidden}|{}|{e}) {}")));
    // The merged cell reaches into the selected row from above.
    constexpr std::u16string_view above = u"T({a}|{b}|{c} / {[d}|{hidden}|{e]}) {}";
    CHECK(resultOf(above, 1, backspace) == print(parse(u"T({a}|{^}|{c} / {}|{hidden}|{}) {}")));
    // The cell above need not say that it starts a merge.
    Document unsaid = withMerge(parse(above).document, 1);
    Table table = get<Table>(body(unsaid), 0);
    Row row = *table.rows.front();
    Cell cell = *row.cells.at(1);
    cell.props = ref(CellProps{});
    row.cells.at(1) = ref(cell);
    table.rows.front() = ref(row);
    unsaid = withBody(unsaid, body(unsaid).replace(0, ref(table)));
    Editor editor(unsaid);
    REQUIRE(editor.setSelection(parse(above).selection).ok());
    REQUIRE(editor.run(backspace(editor.context())).ok());
    CHECK(print(editor.document(), editor.selection()) ==
          print(parse(u"T({a}|{^}|{c} / {}|{hidden}|{}) {}")));
    const Marked start = parse(above);
    const Slice slice = copySlice(withMerge(start.document, 1), start.selection);
    CHECK(print(slice.content, {}) == print(parse(u"T({d}|{b}|{e})").document, {}));
}

TEST_CASE("the plain text of copied cells leaves out what a merge hides") {
    const Marked start = parse(u"T({a[a}|{b}|{c} / {hidden} {too}|{d}|{e]}) {}");
    const Slice slice = copySlice(withMerge(start.document, 0), start.selection);
    CHECK(plainText(slice) == u"aa\tb\tc\n\td\te\n");
    CHECK(print(slice.content, {}) == print(parse(u"T({aa}|{b}|{c} / {hidden} {too}|{d}|{e})").document, {}));
}

} // namespace de::test::cell_selection
