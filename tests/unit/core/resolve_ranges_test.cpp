#include "support/resolve.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>

// Accepting and rejecting what is selected (SPEC 6.5), and how many steps resolving takes.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::resolving_ranges {

namespace {

Command acceptIt() { return selected(Resolution::Accept); }
Command rejectIt() { return selected(Resolution::Reject); }

} // namespace

TEST_CASE("resolving part of a run splits it") {
    check(u"{a+b[cd]e+f}", acceptIt(), u"{a+b+[cd]+e+f}");
    check(u"{a+b[cd]e+f}", rejectIt(), u"{a+b^e+f}");
    check(u"{a-b]cd[e-f}", acceptIt(), u"{a-b^e-f}");
    check(u"{a-b]cd[e-f}", rejectIt(), u"{a-b-]cd[-e-f}");
    check(u"{\"*b[c]d*\"}", rejectIt(), u"{\"*b*\"[c]\"*d*\"}");
    check(u"{+@a[b]c@+}", rejectIt(), u"{+@a^c@+}");
    check(u"{+@a[b]c@+}", acceptIt(), u"{+@a^c@+}");
}

TEST_CASE("resolving a deletion over paragraphs takes only what is selected") {
    check(u"{a-b[c-}- {-d]e-}- {-f-g}", acceptIt(), u"{a-b^e-}- {-f-g}");
    check(u"{a-b[c-}- {-d]e-}- {-f-g}", rejectIt(), u"{a-b-[c} {d]-e-}- {-f-g}");
    check(u"{a[}- {]b}", acceptIt(), u"{a^b}");
    check(u"{[a]}- {b}", acceptIt(), u"{[a]}- {b}"); // the end is not selected
    check(u"{[a}- {]}- {b}", acceptIt(), u"{[a]}- {b}");
}

TEST_CASE("the last paragraph end of a story belongs to a range that ends there") {
    check(u"{[a+b+]}+", acceptIt(), u"{[ab]}");
    check(u"{[a}- {b]}-", rejectIt(), u"{[a} {b]}");
    check(u"{[a]+b+}+", acceptIt(), u"{[a]+b+}+");
}

TEST_CASE("a range means the formatting of all that it touches") {
    check(u"c{a[b} c{c]d}p c{e}p", acceptIt(), u"c{a[b} c{c]d} c{e}p");
    check(u"c{a^b}p", rejectIt(), u"{a^b}");
}

TEST_CASE("a row or cell is meant if all of its text is selected") {
    check(u"{x} T(-{[-a-}-|{-b]-}- / {c}) {}", acceptIt(), u"{x^} T({c}) {}");
    check(u"{x} T(-{-a[b]c-}- / {d}) {}", acceptIt(), u"{x} T(-{-a^c-}- / {d}) {}");
    check(u"{x} T(+{a[b}|{c]}) {}", rejectIt(), u"{x} T(+{a[b}|{c]}) {}");
    check(u"{[x} T(+{+a+}+ / +{+b+}+) {]}", rejectIt(), u"{[x} {]}");
    check(u"{x} T({a}|:-{[b]}) {}", acceptIt(), u"{x} T({a^}) {}");
}

TEST_CASE("a row or cell that is covered has nothing marked afterwards") {
    // The last paragraph end is in it, although no selection goes over that alone.
    check(u"T(-{[-a-}-|{-b]-}- / -{-c-}-|{}-) {}", rejectIt(), u"T({[a}|{b]} / -{-c-}-|{}-) {}");
    check(u"T(+{[+a+}+|{+b]+}+ / {c}|{}) {}", acceptIt(), u"T({[a}|{b]} / {c}|{}) {}");
    check(u"T({a}|:-{[-b]-}-) {}", rejectIt(), u"T({a}|{[b]}) {}");
    check(u"T({a}|:+{[+b+}+ {+c]+}+) {}", acceptIt(), u"T({a}|{[b} {c]}) {}");
    check(u"T(+{+a+}+ T(+{[+b]+}+) {}+) {}", acceptIt(), u"T(+{+a+}+ T({[b]}) {}+) {}");
    check(u"T(+{[+a+}+ T(+{+b+}+) {+c]+}+) {}", acceptIt(), u"T({[a} T({b}) {c]}) {}");
    // Only rows and cells have one that no selection reaches over.
    check(u"W({[+a+]}+) {b}", acceptIt(), u"W({[a]}+) {b}");
    // Not that of a cell of which only a part is selected.
    check(u"T(-{-a[b]-}-) {}", rejectIt(), u"T(-{-a-[b]}-) {}");
}

TEST_CASE("a covered cell has nothing marked in nested rows without cells either") {
    const auto props = ref(PropsChange<TableProps>{notation::infoOf(false), emptyOf<TableProps>()});
    Row empty = row();
    empty.marks = notation::insertedByAnn();
    Table nested = table(empty);
    nested.propsChange = props;
    const Document document = doc(table(row(cell(p(u"a"), nested, p(u"b")), cell(nested, p(u"c")))), p());
    const std::vector<BlockId> ids = [&] {
        std::vector<BlockId> result;
        for (const auto& [id, paragraph] : paragraphsOf(document))
            result.push_back(id);
        return result;
    }();
    Editor editor(document);
    const RevisionFilter first{TextRange{{ids[0], 0}, {ids[1], 1}}, {}, {}};
    REQUIRE(editor.run(resolveRevisions(editor.context(), first, Resolution::Accept)).ok());
    const auto nestedIn = [&](std::size_t cell, std::size_t index) {
        return get<Table>(get<Table>(body(editor.document()), 0).rows[0]->cells[cell]->children, index);
    };
    CHECK(nestedIn(0, 1).propsChange == nullptr);
    CHECK(nestedIn(0, 1).rows[0]->marks == nullptr);
    CHECK(nestedIn(1, 0).propsChange == props);
    CHECK(nestedIn(1, 0).rows[0]->marks == notation::insertedByAnn());
}

TEST_CASE("a range, an author and a kind together mean what all of them mean") {
    check(u"{+a+[+b+&c&@d@]&e&}", selected(Resolution::Accept, by(u"Bo")), u"{+a+[+b+c]&e&}");
    check(u"{[+b+&c&-d-]}", selected(Resolution::Reject, only(RevisionKind::Insertion)), u"{[-d-]}");
}

TEST_CASE("the steps of resolving do not grow with the changes") {
    const auto stepsFor = [](std::size_t count, const Command& command) {
        std::u16string text;
        std::u16string rows;
        for (std::size_t i = 0; i < count; ++i) {
            text += u"{a+b+c-d-}- H{\"*e*\"}+ c{-f-}p ";
            rows += std::u16string(i > 0 ? u"/" : u"") + u"+{+a+}+|{-b-}- / -{}-|{} / {-c-}-{}|{+d+e} ";
        }
        text += u"T(" + rows + u") {}";
        Editor editor(parse(text).document);
        return command(editor.context()).steps.size();
    };
    for (const Command& command : {accept(), reject()}) {
        CHECK(stepsFor(2, command) == 1);
        CHECK(stepsFor(40, command) == 1);
    }
}

} // namespace de::test::resolving_ranges
