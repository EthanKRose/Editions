#include "core/commands/format.h"

#include "core/commands/list.h"
#include "core/commands/text.h"
#include "core/derived/list_labels.h"
#include "support/commands.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Formatting, styles and lists (SPEC 5.5). support/notation.h explains how the documents are written.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::format_commands {

namespace {

Command runProps(const RunPropsPatch& patch) {
    return [patch = patch](const EditContext& context) { return applyRunProps(context, patch); };
}
Command paragraphProps(const ParagraphPropsPatch& patch) {
    return [patch = patch](const EditContext& c) { return applyParagraphProps(c, patch); };
}
Command style(const StyleId& id) {
    return [id = id](const EditContext& context) {
        const Result<Transaction> result = applyStyle(context, id);
        REQUIRE(result.ok());
        return result.value();
    };
}
Command list(std::uint64_t id) {
    return [id](const EditContext& context) {
        const Result<Transaction> result = setList(context, {id});
        REQUIRE(result.ok());
        return result.value();
    };
}
Command deeper(int by) {
    return [by](const EditContext& context) { return changeListLevel(context, by); };
}

Transaction makeBold(const EditContext& context) {
    return applyRunProps(context, RunPropsPatch().set(&RunProps::bold, true));
}
Transaction clearBold(const EditContext& context) {
    return applyRunProps(context, RunPropsPatch().clear(&RunProps::bold));
}
Transaction center(const EditContext& context) {
    return applyParagraphProps(context,
                               ParagraphPropsPatch().set(&ParagraphProps::alignment, Alignment::Center));
}
Transaction numbers(const EditContext& context) { return startList(context, ListKind::Numbered); }
Transaction bullets(const EditContext& context) { return startList(context, ListKind::Bulleted); }

struct Session {
    explicit Session(std::u16string_view text) : Session(parse(text)) {}
    explicit Session(const Marked& marked) : editor(marked.document) {
        REQUIRE(editor.setSelection(marked.selection).ok());
    }
    void run(const Command& command) { REQUIRE(editor.run(command(editor.context())).ok()); }
    void type(const std::u16string& text) {
        run([&text](const EditContext& context) { return insertText(context, text); });
    }
    std::string shown() const { return print(editor.document(), editor.selection()); }

    Editor editor;
};

} // namespace

// --- Text

TEST_CASE("a patch sets, clears and leaves alone") {
    RunProps old = bold();
    old.italic = true;
    old.size = 5;
    const RunProps now = RunPropsPatch()
                             .set(&RunProps::caps, false)
                             .set(&RunProps::size, 7)
                             .clear(&RunProps::bold)
                             .applied(old);
    CHECK(now.caps == false);
    CHECK(now.size == 7);
    CHECK_FALSE(now.bold.has_value());
    CHECK(now.italic == true);
}

TEST_CASE("text formatting changes the selected text and the selected paragraph ends") {
    check(u"{a[b]c}", makeBold, u"{a[*b*]c}");
    check(u"{a]b[c}", makeBold, u"{a]*b*[c}");
    check(u"{a[b} {c} {} {d]e}", makeBold, u"{a[*b*}b {*c*}b {}b {*d*]e}");
    check(u"{a[b} T({c}|{d]e}) {}", makeBold, u"{a[*b*}b T({*c*}b|{*d*]e}) {}");
    check(u"{a[*b*]c}", clearBold, u"{a[b]c}");
    check(u"{[a$b$*c*]}", makeBold, u"{[*a$b$c*]}");
    check(u"{a[b]}", makeBold, u"{a[*b*]}"); // the end is not selected
    check(u"{ae[\u0301b]}", makeBold, u"{a*e[\u0301b*]}");
}

TEST_CASE("text formatting keeps links and tracked changes and leaves no equal neighbours") {
    check(u"{a[b_cd_+e+]}", makeBold, u"{a[*b_cd_+e+*]}");
    check(u"{*a*[b]*c*}", makeBold, u"{*a[b]c*}");
    Session s(u"{*a*[b]*c*}");
    s.run(makeBold);
    CHECK(get<Paragraph>(body(s.editor.document()), 0).runs.size() == 1);
}

TEST_CASE("one patch is one step per paragraph for the text, and one for each selected end") {
    const Marked m = parse(u"{[a*b*$c$_d_e} {f*g*]}");
    Editor editor(m.document);
    REQUIRE(editor.setSelection(m.selection).ok());
    CHECK(runProps(RunPropsPatch().set(&RunProps::caps, true))(editor.context()).steps.size() == 3);
    // What already looks that way takes none.
    check(u"{[*ab*]}", makeBold, u"{[*ab*]}");
    check(u"{[*ab*}b {*c*]}", makeBold, u"{[*ab*}b {*c*]}");
}

TEST_CASE("formatting takes one step for each outermost table, however many cells it has") {
    // Paragraphs before, between and after; tables in tables, in a content control and in a contents list.
    const std::u16string fewCells = u"{[a} T({b}) {c} W(T({d}) {}) F({e} T({f}) {g}) {h]}";
    const std::u16string manyCells = u"{[a} T({b}{i}|{j}T({k}|{l}){m} / {n}|{o}) {c} "
                                     u"W(T({d}|{p} / {q}|{r} / {s}|{t}) {}) F({e} T({f}|{u}) {g}) {h]}";
    const auto withStyles = [](const Document& document) {
        StyleSheet styles = *document.styles;
        Style strong;
        strong.id = "S";
        strong.kind = StyleKind::Character;
        styles.styles.push_back(ref(strong));
        strong.id = "P";
        strong.kind = StyleKind::Paragraph;
        styles.styles.push_back(ref(strong));
        Document result = document;
        result.styles = ref(styles);
        return result;
    };
    const std::vector<Command> commands{makeBold, center,    style("S"), style("P"),
                                        numbers,  deeper(1), list(0)};
    for (const bool tracking : {false, true}) {
        std::vector<std::vector<std::size_t>> counts;
        for (const std::u16string& text : {fewCells, manyCells}) {
            Marked marked = parse(text);
            marked.document = withStyles(marked.document);
            Session s(marked);
            s.editor.setTracking(tracking);
            counts.emplace_back();
            for (const Command& command : commands) {
                const Transaction transaction = command(s.editor.context());
                std::size_t tables = 0;
                for (const Step& step : transaction.steps)
                    tables += std::holds_alternative<ReplaceChildren>(step) ? 1U : 0U;
                CHECK(tables == 3);
                counts.back().push_back(transaction.steps.size());
                const Document before = s.editor.document();
                REQUIRE(s.editor.run(transaction).ok());
                CHECK(s.editor.selection() == marked.selection);
                const Document after = s.editor.document();
                REQUIRE(s.editor.undo());
                CHECK(s.editor.document() == before);
                REQUIRE(s.editor.redo());
                CHECK(s.editor.document() == after);
            }
        }
        CHECK(counts.at(0) == counts.at(1));
    }
}

TEST_CASE("the steps of formatting are in reading order, and only for what is selected") {
    const auto tablesAmongSteps = [](std::u16string_view text) {
        Session s(text);
        const Transaction transaction = center(s.editor.context());
        std::string result;
        for (const Step& step : transaction.steps)
            result += std::holds_alternative<ReplaceChildren>(step) ? 'T' : 'p';
        return result;
    };
    CHECK(tablesAmongSteps(u"T({a}) {[b} T({c}|{T}) {d} T({e} T({f})) T({g}) {h]} T({i}) {}") == "pTpTTp");
    CHECK(tablesAmongSteps(u"T({a}) {[b]} T({c}) {}") == "p");
    CHECK(tablesAmongSteps(u"{a} T({b}|T({c}) {[d}|{e]f}) {}") == "T");
}

TEST_CASE("paragraphs that get equal properties from a command share them") {
    // As a file has them: an object of its own for each paragraph, also with equal ones apart from each
    // other.
    Marked marked = parse(u"{[a} {b} {c} T({d}|{e}) {f]}");
    std::size_t number = 0;
    for (const auto& [id, old] : paragraphsOf(marked.document)) {
        const ParagraphProps props = only(&ParagraphProps::spaceBefore, Emu{number++ % 2 == 0 ? 0 : 5});
        marked.document = withBody(
            marked.document, withParagraph(body(marked.document), id,
                                           [&props](Paragraph& paragraph) { paragraph.props = ref(props); }));
    }
    for (const bool tracking : {false, true})
        for (const Command& command : {Command(center), Command(numbers), Command(bullets)}) {
            Session s(marked);
            s.editor.setTracking(tracking);
            s.run(command);
            std::set<const ParagraphProps*> objects;
            for (const auto& [id, paragraph] : paragraphsOf(s.editor.document()))
                objects.insert(paragraph->props.get());
            CHECK(objects.size() == 2);
        }
}

TEST_CASE("formatting in a table changes what is selected and nothing else") {
    check(u"{a[b} T({c$d$_e_}|{} / {*f*}b|{g}T({h}|{i]j}){k}) {l}", makeBold,
          u"{a[*b*}b T({*c$d$_e_*}b|{}b / {*f*}b|{*g*}bT({*h*}b|{*i*]j}){k}) {l}");
    check(u"T({a[b]c}|{d}) {}", makeBold, u"T({a[*b*]c}|{d}) {}");
    // What does not change is shared with the old version, and takes no step.
    check(u"T({[*ab*}b|{*c*]}b) {}", makeBold, u"T({[*ab*}b|{*c*]}b) {}");
    check(u"T({[*ab*}b|{*c*]}) {}", makeBold, u"T({[*ab*}b|{*c*]}b) {}"); // whole cells, with each end
    Session s(u"T({a}|{[b]} / {c}|{d}) {}");
    const Document before = s.editor.document();
    s.run(makeBold);
    const auto& was = get<Table>(body(before), 0);
    const auto& now = get<Table>(body(s.editor.document()), 0);
    CHECK(now.rows.at(0)->cells.at(0) == was.rows.at(0)->cells.at(0));
    CHECK(now.rows.at(1) == was.rows.at(1));
}

TEST_CASE("at a caret in an empty paragraph the mark is formatted") {
    check(u"{^}", makeBold, u"{^}b");
    check(u"{^}b", clearBold, u"{^}");
    check(u"T({^}) {}", makeBold, u"T({^}b) {}");
    Session s(u"{^}");
    s.run(makeBold);
    s.type(u"x");
    CHECK(s.shown() == "{*x*^}b");
}

TEST_CASE("formatting chosen at a caret waits for the next typed text") {
    Session s(u"{a^b}");
    s.run(makeBold);
    CHECK_FALSE(s.editor.isModified());
    CHECK_FALSE(s.editor.undoLabel().has_value());
    CHECK(s.shown() == "{a^b}");
    REQUIRE(s.editor.context().typingProps);
    CHECK(s.editor.context().typingProps->bold == true);

    SECTION("which then goes on with it") {
        s.type(u"x");
        CHECK(s.editor.context().typingProps == nullptr);
        s.type(u"y");
        CHECK(s.shown() == "{a*xy*^b}");
    }
    SECTION("and more can be chosen") {
        s.run(runProps(RunPropsPatch().set(&RunProps::italic, true)));
        s.type(u"x");
        CHECK(s.shown() == "{a*$x*$^b}");
    }
    SECTION("or it is taken back") {
        s.run(clearBold);
        s.type(u"x");
        CHECK(s.shown() == "{ax^b}");
    }
    SECTION("a paragraph command does not drop it") {
        s.run(center);
        s.type(u"x");
        CHECK(s.shown() == "c{a*x*^b}");
    }
    SECTION("setting the same selection does not drop it") {
        REQUIRE(s.editor.setSelection(s.editor.selection()).ok());
        s.type(u"x");
        CHECK(s.shown() == "{a*x*^b}");
    }
    SECTION("another selection drops it") {
        const Selection here = s.editor.selection();
        REQUIRE(s.editor.setSelection({{{1}, 0}, {{1}, 0}}).ok());
        REQUIRE(s.editor.setSelection(here).ok());
        s.type(u"x");
        CHECK(s.shown() == "{ax^b}");
    }
    SECTION("a failed transaction does not drop it") {
        REQUIRE_FALSE(s.editor.run({{ReplaceText{{99}, 0, 0, {}}}, {}}).ok());
        s.type(u"x");
        CHECK(s.shown() == "{a*x*^b}");
    }
    SECTION("undo and redo drop it") {
        s.run(center);
        REQUIRE(s.editor.undo());
        CHECK(s.editor.context().typingProps == nullptr);
        s.run(makeBold);
        REQUIRE(s.editor.redo());
        CHECK(s.editor.context().typingProps == nullptr);
    }
    SECTION("what is left empty meanwhile is formatted along with it") {
        s.run([](const EditContext& c) { return deleteSelection(c, DeleteUnit::GraphemeAfter); });
        CHECK(s.shown() == "{a^}");
        s.run(runProps(RunPropsPatch().set(&RunProps::italic, true)));
        s.type(u"x");
        CHECK(s.shown() == "{a*$x*$^}");
    }
}

TEST_CASE("formatting chosen at a caret goes on after Enter") {
    Session s(u"{a^}");
    s.run(makeBold);
    s.run(splitParagraph);
    CHECK(s.shown() == "{a} {^}b");
    s.type(u"x");
    CHECK(s.shown() == "{a} {*x*^}b");
    s.run(clearBold);
    s.run(splitParagraph);
    CHECK(s.shown() == "{a} {*x*}b {^}");
}

TEST_CASE("the empty last paragraph of a story is formatted with the ones before it") {
    check(u"{a[b} {]}", makeBold, u"{a[*b*}b {]}b");
    check(u"{a[b} {]}", center, u"c{a[b} c{]}");
    check(u"{a[b} W({]})", center, u"c{a[b} W(c{]})");
    check(u"{a[b} {]}", center, u"c{a[b} c{]}", StoryKind::Header);
    check(u"{a[b} {]}", numbers, u"n3l0{a[b} n3l0{]}");
    // Another paragraph that the selection only reaches the start of is not.
    check(u"{a[b} {]} {c}", makeBold, u"{a[*b*}b {]} {c}");
    check(u"{a[b} {]} {c}", center, u"c{a[b} {]} {c}");
    check(u"{a[b} T({]}) {}", center, u"c{a[b} T({]}) {}");
    check(u"{a[b} {]c}", makeBold, u"{a[*b*}b {]c}");
}

TEST_CASE("formatting chosen in a paragraph that then became empty stays in step with its mark") {
    Session s(u"{^a}");
    s.run(makeBold);
    s.run([](const EditContext& c) { return deleteSelection(c, DeleteUnit::GraphemeAfter); });
    s.run(clearBold);
    s.type(u"x");
    CHECK(s.shown() == "{x^}");
}

// --- Paragraphs

TEST_CASE("paragraph formatting changes each paragraph that the selection touches") {
    check(u"{a^b} {c}", center, u"c{a^b} {c}");
    check(u"{a[b} {c} {d]e}", center, u"c{a[b} c{c} c{d]e}");
    check(u"{a]b} {c} {d[e}", center, u"c{a]b} c{c} c{d[e}");
    check(u"{a[b} T({c}|{d]}) {}", center, u"c{a[b} T(c{c}|c{d]}) {}");
    check(u"{[a} {]b}", center, u"c{[a} {]b}"); // only the start of the last one is reached
    check(u"{^}", center, u"c{^}");
    check(u"c{a[b} c{c]}", center, u"c{a[b} c{c]}");
    check(u"Hc{^a}Sb", paragraphProps(ParagraphPropsPatch().clear(&ParagraphProps::alignment)), u"H{^a}Sb");
}

TEST_CASE("the look of a selection is that of all of its text and of its first paragraph") {
    const auto lookAt = [](Document document, std::size_t from, std::uint32_t begin, std::size_t to,
                           std::uint32_t end) {
        Editor editor(std::move(document));
        std::vector<BlockId> ids;
        for (const auto& [id, paragraph] : paragraphsOf(editor.document()))
            ids.push_back(id);
        REQUIRE(editor.setSelection({{ids.at(from), begin}, {ids.at(to), end}}).ok());
        return lookOf(editor.context());
    };
    const RunProps isBold = only(&RunProps::bold, true);
    StyleSheet sheet;
    Style strong, grid;
    strong.id = "Heading";
    strong.run = ref(isBold);
    strong.paragraph = ref(only(&ParagraphProps::alignment, Alignment::Center));
    grid.id = "Grid";
    grid.kind = StyleKind::Table;
    grid.run = strong.run;
    grid.paragraph = ref(only(&ParagraphProps::rightToLeft, true));
    sheet.styles = {ref(strong), ref(grid)};
    Paragraph styled = p(u"styled"), empty = p(), mixed = p({r(u"ab", isBold), r(u"cd")});
    styled.props = ref(only(&ParagraphProps::style, "Heading"));
    empty.mark.props = ref(isBold);
    Table table = test::table(row(cell(p(u"cell"))));
    table.props = ref(only(&TableProps::style, "Grid"));
    Document document = doc(mixed, styled, empty, table, p(u"end"));
    document.styles = ref(sheet);

    CHECK(lookAt(document, 0, 0, 0, 2).bold);
    CHECK_FALSE(lookAt(document, 0, 0, 0, 3).bold);
    CHECK_FALSE(lookAt(document, 0, 3, 0, 0).bold); // backwards
    CHECK(lookAt(document, 0, 2, 0, 2).bold);       // like the letter before
    CHECK_FALSE(lookAt(document, 0, 3, 0, 3).bold);
    CHECK(lookAt(document, 0, 4, 1, 3).bold); // only the end of the first one
    CHECK(lookAt(document, 1, 0, 3, 4).bold); // with the empty one, and the style of the table
    CHECK_FALSE(lookAt(document, 1, 0, 4, 1).bold);
    CHECK_FALSE(lookAt(document, 0, 4, 1, 0).bold); // no text at all
    CHECK(lookAt(document, 2, 0, 2, 0).bold);
    CHECK_FALSE(lookAt(document, 1, 0, 1, 2).italic);
    CHECK(lookAt(document, 0, 4, 1, 3).alignment == Alignment::Start);
    CHECK(lookAt(document, 1, 0, 4, 1).alignment == Alignment::Center);
    CHECK(lookAt(document, 4, 1, 1, 0).alignment == Alignment::Center);
    CHECK_FALSE(lookAt(document, 2, 0, 2, 0).isRightToLeft);
    CHECK(lookAt(document, 3, 0, 3, 0).isRightToLeft);
    CHECK(lookAt(doc(p({r(u"ab", isBold)}), p()), 0, 0, 1, 0).bold); // of the last one nothing is selected

    Editor editor(document); // what is chosen for the next text
    REQUIRE(editor.run(applyRunProps(editor.context(), RunPropsPatch().set(&RunProps::italic, true))).ok());
    CHECK(lookOf(editor.context()).italic);
}

TEST_CASE("aligning to a side of the page counts the direction of each paragraph") {
    // By its own properties, by its style and by the style of the table around it.
    StyleSheet sheet;
    Style right, grid;
    right.id = "Right";
    right.paragraph = ref(only(&ParagraphProps::rightToLeft, true));
    grid.id = "Grid";
    grid.kind = StyleKind::Table;
    grid.paragraph = right.paragraph;
    sheet.styles = {ref(right), ref(grid)};
    Paragraph direct = p(u"b"), styled = p(u"c");
    direct.props = right.paragraph;
    styled.props = ref(only(&ParagraphProps::style, "Right"));
    Table table = test::table(row(cell(p(u"d"))));
    table.props = ref(only(&TableProps::style, "Grid"));
    Document document = doc(p(u"a"), direct, styled, table, p(u"e"));
    document.styles = ref(sheet);

    Editor editor(document);
    std::vector<BlockId> ids;
    for (const auto& [id, paragraph] : paragraphsOf(document))
        ids.push_back(id);
    REQUIRE(ids.size() == 5);
    REQUIRE(editor.setSelection({{ids.front(), 0}, {ids.back(), 1}}).ok());
    const auto alignments = [&] {
        std::vector<Alignment> result;
        for (const auto& [id, paragraph] : paragraphsOf(editor.document()))
            result.push_back(paragraph->props->alignment.value_or(Alignment::Distribute));
        return result;
    };
    constexpr Alignment start = Alignment::Start, end = Alignment::End;
    REQUIRE(editor.run(alignTo(editor.context(), PageSide::Left)).ok());
    CHECK(alignments() == std::vector{start, end, end, end, start});
    CHECK(editor.undoLabel() == UndoLabel::ParagraphFormat);
    REQUIRE(editor.run(alignTo(editor.context(), PageSide::Right)).ok());
    CHECK(alignments() == std::vector{end, start, start, start, end});
}

TEST_CASE("paragraph formatting keeps a tracked change of the paragraph") {
    Marked m = parse(u"{^a}");
    const auto change =
        ref(PropsChange<ParagraphProps>{ref(RevisionInfo{u"Ann", "2026"}), ref(ParagraphProps{})});
    m.document = withBody(m.document, withParagraph(body(m.document), {1},
                                                    [&](Paragraph& each) { each.propsChange = change; }));
    Session s(m);
    s.run(center);
    CHECK(get<Paragraph>(body(s.editor.document()), 0).propsChange == change);
}

TEST_CASE("a paragraph style replaces the direct paragraph formatting and keeps that of the text") {
    check(u"n1l1ci{a[*b*}Sb H{c]}", style("Heading"), u"H{a[*b*}Sb H{c]}");
    check(u"L{^a}", style("Normal"), u"N{^a}");
    check(u"Ln0{^a}", style("ListItem"), u"L{^a}");
    Marked m = parse(u"c{^a}");
    ParagraphProps props = *get<Paragraph>(body(m.document), 0).props;
    props.unknown.elements.push_back({"<w:framePr/>", {}, {}, {}, {}});
    m.document = withBody(
        m.document, withParagraph(body(m.document), {1}, [&](Paragraph& each) { each.props = ref(props); }));
    Session s(m);
    s.run(style("Quote"));
    const ParagraphProps& now = *get<Paragraph>(body(s.editor.document()), 0).props;
    CHECK(now.style == "Quote");
    CHECK_FALSE(now.alignment.has_value());
    CHECK(now.unknown == props.unknown); // preserved content (SPEC 8.4)
}

TEST_CASE("a character style goes to the text, and other styles are refused") {
    Session s(u"{a[b]}");
    s.run(style("Strong"));
    const Paragraph& now = get<Paragraph>(body(s.editor.document()), 0);
    REQUIRE(now.runs.size() == 2);
    CHECK(now.runs[1].props->style == "Strong");
    CHECK_FALSE(now.props->style.has_value());
    CHECK_FALSE(applyStyle(s.editor.context(), "NoSuchStyle").ok());
    StyleSheet sheet = *s.editor.document().styles;
    Style grid;
    grid.id = "Grid";
    grid.kind = StyleKind::Table;
    sheet.styles.push_back(ref(grid));
    REQUIRE(s.editor.run({{SetPart{ref(sheet)}}, {}}).ok());
    CHECK_FALSE(applyStyle(s.editor.context(), "Grid").ok());
}

// --- Lists

TEST_CASE("paragraphs are put into a list and taken out of it") {
    check(u"{a[b} c{c]}", list(1), u"n1l0{a[b} cn1l0{c]}");
    check(u"n1l3{^a}", list(2), u"n2l3{^a}");
    check(u"i{^a}", list(1), u"n1l0{^a}"); // a direct indent would hide that of the level
    check(u"cn1l3{^a}", list(0), u"c{^a}");
    check(u"L{^a}", list(0), u"Ln0{^a}");
    check(u"{^a}", list(0), u"{^a}");
    check(u"n1l0{^a}", list(1), u"n1l0{^a}");
    Session s(u"{^a}");
    CHECK_FALSE(setList(s.editor.context(), {77}).ok());
}

TEST_CASE("a list level goes up and down within the nine there are") {
    check(u"n1{a[b} {c} n1l2{d]}", deeper(1), u"n1l1{a[b} {c} n1l3{d]}");
    check(u"n1l1{^a}", deeper(-1), u"n1l0{^a}");
    check(u"n1l0{^a}", deeper(-1), u"n1l0{^a}");
    check(u"n1l8{^a}", deeper(1), u"n1l8{^a}");
    check(u"n1{^a}", deeper(2147483647), u"n1l8{^a}");
    check(u"n1l3{^a}", deeper(-2147483647 - 1), u"n1l0{^a}");
    check(u"L{^a}", deeper(1), u"Ln1l1{^a}"); // from the style: the paragraph names the list itself now
    check(u"n1i{^a}", deeper(1), u"n1l1{^a}");
    check(u"{^a}", deeper(1), u"{^a}");
}

TEST_CASE("a new list continues the paragraph directly before if that is of the same kind") {
    check(u"n1l1{a} {^b}", numbers, u"n1l1{a} n1l1{^b}");
    check(u"n2{a} {b[} {c]d}", bullets, u"n2{a} n2l0{b[} n2l0{c]d}");
    check(u"L{a} {^b}", numbers, u"L{a} n1l0{^b}"); // a list from the style
    check(u"n1{a} {^b}", bullets, u"n1{a} n3l0{^b}");
    check(u"n1{a} {} {^b}", numbers, u"n1{a} {} n3l0{^b}");       // not directly before
    check(u"n1{a} T({^b}) {}", numbers, u"n1{a} T(n3l0{^b}) {}"); // not the same parent
    check(u"n1{a} O {^b}", numbers, u"n1{a} O n3l0{^b}");
}

TEST_CASE("starting a list on items of another kind keeps their levels, and on the same kind extends it") {
    check(u"n1{[a} n1l1{b]}", bullets, u"n3l0{[a} n3l1{b]}");
    check(u"n1l2{[a} {b]}", numbers, u"n1l2{[a} n1l2{b]}");
    check(u"n1{^a}", numbers, u"n1{^a}");
}

TEST_CASE("a new list has nine levels, its own count and working labels") {
    Session s(u"n1{a} {b} {[c} {d} {e]f}");
    s.run(numbers);
    const std::vector<ListLabel> labels = computeListLabels(s.editor.document());
    REQUIRE(labels.size() == 4);
    CHECK(labels[1].text == u"1.");
    CHECK(labels[3].text == u"3.");
    CHECK(s.editor.undoLabel() == UndoLabel::List);

    const Numbering& numbering = *s.editor.document().numbering;
    REQUIRE(numbering.abstracts.size() == 3);
    REQUIRE(numbering.abstracts[2].levels.size() == 9);
    for (std::uint32_t level = 0; level < 9; ++level) {
        CHECK(numbering.abstracts[2].levels[level].level == level);
        CHECK(numbering.abstracts[2].levels[level].paragraph->indentStart == fromPoints(36.0 * (level + 1)));
    }
    REQUIRE(s.editor.undo());
    CHECK(s.editor.document().numbering->abstracts.size() == 2);

    s.run(bullets);
    for (const ListLabel& label : computeListLabels(s.editor.document()))
        if (label.list != NumId{1})
            CHECK(label.text == u"\u2022");
}

TEST_CASE("each kind of formatting command has its own undo label") {
    Session s(u"{a[b]}");
    const std::vector<std::pair<Command, UndoLabel>> all{{makeBold, UndoLabel::CharacterFormat},
                                                         {center, UndoLabel::ParagraphFormat},
                                                         {style("Quote"), UndoLabel::ParagraphStyle},
                                                         {numbers, UndoLabel::List},
                                                         {deeper(1), UndoLabel::List},
                                                         {list(0), UndoLabel::List}};
    for (const auto& [command, label] : all) {
        s.run(command);
        CHECK(s.editor.undoLabel() == label);
    }
}

TEST_CASE("the look of text and paragraphs is empty where the selection is mixed") {
    const auto lookAt = [](std::u16string_view text) {
        const Marked marked = parse(text);
        Editor editor(marked.document);
        REQUIRE(editor.setSelection(marked.selection).ok());
        return textLookOf(editor.context());
    };
    using enum Alignment;
    const TextLook same = lookAt(u"{a*[bc]*d}");
    CHECK(same.text.bold == true);
    CHECK(same.text.italic == false);
    CHECK(same.text.size.has_value());
    CHECK(same.paragraph.alignment == Start);

    const TextLook mixed = lookAt(u"{a[b*c]*}");
    CHECK_FALSE(mixed.text.bold.has_value());
    CHECK(mixed.text.italic == false);

    CHECK(lookAt(u"{*a^*b}").text.bold == true); // what is typed next
    CHECK(lookAt(u"c{^}").paragraph.alignment == Center);

    const TextLook several = lookAt(u"Hc{a[b} T(c{*x*}) {]*c*}");
    CHECK_FALSE(several.text.bold.has_value());
    CHECK(several.paragraph.alignment == Center); // the last one is only reached
    CHECK_FALSE(several.paragraph.style.has_value());
    CHECK_FALSE(lookAt(u"c{a[b} {c]d}").paragraph.alignment.has_value());

    const TextLook list = lookAt(u"n1{a^}");
    CHECK(list.paragraph.numbering == NumId{1});

    const TextLook ends = lookAt(u"{*a*[} {]b}"); // only the end of a paragraph
    CHECK(ends.text.bold == true);
}

TEST_CASE("the look of text takes in what is set for typing") {
    Editor editor(parse(u"{a}").document);
    REQUIRE(editor.setSelection({{{1}, 1}, {{1}, 1}}).ok());
    REQUIRE(editor.run(applyRunProps(editor.context(), RunPropsPatch().set(&RunProps::italic, true))).ok());
    CHECK(textLookOf(editor.context()).text.italic == true);
}

} // namespace de::test::format_commands
