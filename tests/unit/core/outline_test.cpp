#include "core/derived/outline.h"

#include "core/base/document_limits.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace de::test::outline {

namespace {

using Entries = std::vector<OutlineEntry>;

OutlineEntry entry(std::uint64_t block, std::uint32_t level, std::u16string text) {
    return {{{block}, 0}, level, std::move(text)};
}
Paragraph heading(int level, Paragraph paragraph) {
    return styled("Heading" + std::to_string(level), std::move(paragraph));
}

} // namespace

TEST_CASE("the outline has all headings of the body in reading order", "[outline]") {
    Row gone = row(cell(heading(1, p(u"in a deleted row"))));
    gone.marks = deleted(r(u"x")).run.marks;
    Cell goneCell = cell(heading(1, p(u"in a deleted cell")));
    goneCell.marks = gone.marks;
    Paragraph direct = p(u"direct");
    direct.props = ref(only(&ParagraphProps::outlineLevel, 6U));
    Paragraph none = heading(1, p(u"made body text"));
    ParagraphProps props = *none.props;
    props.outlineLevel = 9;
    none.props = ref(props);
    const Document document =
        builtIn(heading(1, p(u"One")), p(u"text"), heading(3, p(u"Skips")),                    // 1 to 3
                table(row(cell(heading(2, p(u"Cell"))), cell(p(u"no"))), gone, row(goneCell)), // 4 to 15
                wrapper(wrapper(heading(6, p(u"Control")))),                                   // 16 to 18
                contents(heading(1, p(u"in a list"))), direct, none, heading(1, p()), heading(1, p(u" \t")),
                heading(1, p(u"Last")), story(StoryKind::Header, heading(1, p(u"header"))),
                story(StoryKind::Footnote, heading(1, p(u"note"))));
    CHECK(computeOutline(document) == Entries{entry(1, 0, u"One"), entry(3, 2, u"Skips"),
                                              entry(7, 1, u"Cell"), entry(18, 5, u"Control"),
                                              entry(21, 6, u"direct"), entry(25, 0, u"Last")});
    CHECK(computeOutline(builtIn(p(u"text"))).empty());
}

TEST_CASE("a heading shows its visible text in one line", "[outline]") {
    const Paragraph mixed =
        p({r(u"a\nb\t"), deleted(r(u"gone")), obj(Break{}), r(u"c", bold()), seq(), deleted(seq()),
           obj(OpaqueInline{ref(OpaqueXml{"<w:x/>", {}, {}, u"label", u"plain"}), MarkerRole::None, {}})});
    const Document document =
        builtIn(heading(1, mixed), heading(1, p({deleted(r(u"all of it"))})), heading(2, p({obj(Break{})})));
    CHECK(computeOutline(document) == Entries{entry(1, 0, u"a b c9")});
    CHECK(computeOutline(document, computeFieldValues(document)) == Entries{entry(1, 0, u"a b c1")});
}

TEST_CASE("a heading leaves out hidden text, also if a style hides it", "[outline]") {
    const RunProps hidden = only(&RunProps::hidden, true);
    Field field;
    field.cached = slice({r(u"b"), r(u"SECRET", hidden)});
    Document document = builtIn(heading(1, p({r(u"a"), r(u"SECRET", hidden), obj(field),
                                              r(u"SECRET", only(&RunProps::style, "Secret"))})),
                                heading(1, p({r(u"SECRET", hidden)})));
    StyleSheet sheet = *document.styles;
    Style style;
    style.id = "Secret";
    style.kind = StyleKind::Character;
    style.run = ref(hidden);
    sheet.styles.push_back(ref(std::move(style)));
    document.styles = ref(std::move(sheet));
    CHECK(computeOutline(document) == Entries{entry(1, 0, u"ab")});
    // As contents lists ask.
    CHECK(headingText(get<Paragraph>(body(document), 0), computeFieldValues(document)) == u"ab");
}

TEST_CASE("fields inside a saved result show theirs, up to a depth", "[outline]") {
    Piece nested = r(u"deepest");
    for (std::size_t depth = 0; depth < 3 * DocumentLimits().fieldNesting; ++depth) {
        Field around;
        around.spec.kind = FieldKind::Unknown;
        around.cached = slice({r(u"("), nested});
        nested = obj(std::move(around));
    }
    const Entries outline = computeOutline(builtIn(heading(1, p({nested}))));
    REQUIRE(outline.size() == 1);
    CHECK(outline.front().text == std::u16string(33, u'('));
}

} // namespace de::test::outline
