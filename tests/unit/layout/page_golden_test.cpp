#include "layout/page_builder.h"

#include "support/boxes.h"
#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/floats.h"
#include "support/golden.h"
#include "support/layout.h"
#include "support/tables.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

// Pages with a body of 100 by 60 points at 10, 10. A letter is 5 points wide and a line 10 high, so a page
// has 6 lines of 20 letters.

// A namespace of its own, so that section() and rows() are these and not those of support/pages.h.
namespace de::test::page_golden {

namespace {

SectionProps section(double width = 120, double height = 80) {
    SectionProps result;
    result.pageWidth = pt(width);
    result.pageHeight = pt(height);
    result.marginLeft = result.marginRight = result.marginTop = result.marginBottom = pt(10);
    return result;
}

void check(const std::string& name, Document document, const SectionProps& last = section()) {
    document.finalSection = ref(last);
    FakeShaper shaper;
    golden::check(name, golden::toJson(layoutAll(document, computeDerivedData(document), shaper)));
}

// Lines that say which one they are, such as "b2".
Paragraph rows(char16_t name, int count, ParagraphProps props = {}) {
    std::u16string text;
    for (int i = 1; i <= count; ++i) {
        text += i > 1 ? u"\n" : u"";
        text += {name, static_cast<char16_t>(u'0' + i)};
    }
    return with(std::move(props), p(text));
}

} // namespace

TEST_CASE("golden pages: sizes and margins of sections, and breaks") {
    Paragraph last = rows(u'a', 2);
    SectionProps wide = section(200, 60);
    wide.marginLeft = pt(30);
    wide.gutter = pt(5);
    last.mark.sectionBreak = ref(wide);
    check("pages-sections", doc(last, rows(u'b', 1), p({r(u"before"), obj(Break{}), r(u"behind")}),
                                rows(u'c', 1, only(&ParagraphProps::pageBreakBefore, true))));
}

TEST_CASE("golden pages: columns, balanced and of given widths, and sections on one page") {
    SectionProps three = section(), given = section();
    three.columnCount = 3;
    three.columnSpacing = pt(8);
    three.columnSeparator = true;
    given.start = SectionStart::Continuous;
    given.unequalColumns = {{pt(30), pt(10)}, {pt(60), 0}};
    Paragraph first = rows(u'a', 7), second = p(u"one two three four five six seven eight nine ten");
    first.mark.sectionBreak = ref(three);
    second.mark.sectionBreak = ref(given);
    SectionProps odd = section();
    odd.start = SectionStart::OddPage;
    check("pages-columns", doc(first, second, p({r(u"left"), obj(Break{BreakKind::Column}), r(u"next")})),
          odd);
}

TEST_CASE("golden pages: a chain of headings, longer than a page and shorter") {
    const ParagraphProps next = only(&ParagraphProps::keepWithNext, true);
    check("pages-keep-next",
          doc(rows(u'a', 1), rows(u'b', 4, next), rows(u'c', 1, next), rows(u'd', 1, next), rows(u'e', 3),
              rows(u'f', 1, next), rows(u'g', 1, next), rows(u'h', 2),
              // From here on no page may end before `q`, so one ends where it is full.
              rows(u'i', 1, next), rows(u'j', 1, next), rows(u'k', 1, next), rows(u'l', 1, next),
              rows(u'm', 1, next), rows(u'n', 1, next), rows(u'o', 1, next), rows(u'p', 1), rows(u'q', 1)));
}

TEST_CASE("golden pages: lines kept together, widows and orphans") {
    const ParagraphProps together = only(&ParagraphProps::keepLinesTogether, true);
    const ParagraphProps controlled = only(&ParagraphProps::widowControl, true);
    check("pages-keep-lines", doc(rows(u'a', 4), rows(u'b', 3, together), rows(u'c', 2, controlled),
                                  rows(u'd', 3, controlled), rows(u'e', 4, controlled)));
}

TEST_CASE("golden pages: space between paragraphs") {
    ParagraphProps spaced;
    spaced.spaceBefore = pt(8);
    spaced.spaceAfter = pt(4);
    ParagraphProps contextual = spaced;
    contextual.contextualSpacing = true;
    check("pages-spacing", doc(rows(u'a', 1, spaced), rows(u'b', 1, spaced), rows(u'c', 1, contextual),
                               rows(u'd', 1, contextual), rows(u'e', 2, spaced)));
}

TEST_CASE("golden pages: borders and shading") {
    ParagraphProps props = boxed();
    props.spaceBefore = pt(1);
    props.spaceAfter = pt(2);
    ParagraphProps divided = props;
    divided.borderBetween = line(BorderStyle::Double);
    divided.indentStart = pt(20);
    divided.indentFirstLine = pt(-8);
    divided.shading = filled();
    ParagraphProps last = only(&ParagraphProps::shading, filled());
    last.rightToLeft = true;
    last.indentStart = pt(10);
    // Two with a line between them, of which the second goes on over the page, two that share a box without
    // one, and one that is only shaded.
    check("pages-boxes", doc(rows(u'a', 1, divided), rows(u'b', 4, divided), rows(u'c', 1, props),
                             rows(u'd', 1, props), rows(u'e', 1, last), rows(u'f', 1)));
}

TEST_CASE("golden pages: containers, and what stands in for tables, pictures, notes and unknown content") {
    Image image;
    image.width = pt(30);
    image.height = pt(25);
    image.layout = FloatLayout{};
    OpaqueBlock chart = opaque();
    chart.xml = ref(OpaqueXml{"<x/>", {}, {}, u"Chart", {}});
    check("pages-containers", doc(contents(rows(u'a', 4), rows(u'b', 4)), wrapper(wrapper(rows(u'c', 2))),
                                  table(row(cell(rows(u'd', 1)), cell(rows(u'e', 2))),
                                        row(cell(table(row(cell(p(u"in"), p()))), p()), cell(rows(u'f', 1)))),
                                  p({r(u"x"), obj(image), r(u"note"), obj(NoteRef{{2}, false})}), chart,
                                  p(u"end"), story(StoryKind::Footnote, p(u"the note"))));
}

TEST_CASE("golden pages: a row split over pages below a repeated header row, and a page header") {
    SectionProps headed = section(120, 90); // the same body, 10 points lower
    headed.marginTop = pt(20);
    headed.marginHeader = pt(5);
    headed.headerDefault = StoryId{2};
    TableProps props = ruled(1);
    props.marginStart = props.marginEnd = pt(3);
    // Page 1 has room for three lines of `c`. Page 2 is full of it, so the header row gives way there, and is
    // back on page 3, where the rest fits below it.
    check("pages-tables",
          doc(p(u"a1"),
              tableOf(props, {30, 50}, with(headerRow(), row(cell(p(u"h1")), cell(p(u"h2")))),
                      row(cell(rows(u'b', 1)), cell(rows(u'c', 9))),
                      row(cell(rows(u'd', 1)), cell(rows(u'e', 1)))),
              p(u"f1"), story(StoryKind::Header, p(u"head"))),
          headed);
}

TEST_CASE("golden pages: merged cells over pages, below a repeated header row and beside a split row") {
    const auto merged = [](VerticalMerge merge, Cell inside, CellProps look = {}) {
        look.verticalMerge = merge;
        return with(look, std::move(inside));
    };
    const auto rest = [&merged] { return merged(VerticalMerge::Continue, cell(p())); };
    TableProps props = ruled(1);
    props.marginStart = props.marginEnd = pt(3);
    CellProps look = only(&CellProps::shading, filled());
    look.verticalAlignment = VerticalAlignment::Center;
    // `b` goes over three rows and both pages, and `d` begins in a row that is split. `g` is in the middle of
    // its cell, which is on one page.
    check("pages-merged",
          doc(tableOf(props, {25, 25, 30},
                      with(headerRow(), row(cell(p(u"h1")), cell(p(u"h2")), cell(p(u"h3")))),
                      row(merged(VerticalMerge::Start, cell(rows(u'b', 9)), look), cell(rows(u'c', 2)),
                          cell(rows(u'x', 1))),
                      row(rest(), merged(VerticalMerge::Start, cell(rows(u'd', 5))), cell(rows(u'e', 7))),
                      row(rest(), rest(), cell(rows(u'f', 1))),
                      row(merged(VerticalMerge::Start, cell(rows(u'g', 1)), look), cell(rows(u'i', 1)),
                          cell(rows(u'j', 1))),
                      row(rest(), cell(rows(u'k', 2)), cell(rows(u'l', 1)))),
              p(u"z1")));
}

// ---- Kinds of layout that meet on a page ----

TEST_CASE("golden pages: a footnote in a column next to a picture with text beside it") {
    SectionProps two = section(300, 130); // columns of 130 points: 26 letters, or 16 beside the picture
    two.columnCount = 2;
    two.columnSpacing = pt(20);
    // One reference is in a line beside the picture. The notes of the columns are not equally high.
    check("pages-column-note-float",
          doc(p({obj(floated(40, 25)), r(u"aaa bbb ccc ddd eee"), obj(NoteRef{{2}, false}),
                 r(u" fff ggg hhh iii jjj kkk")}),
              rows(u'b', 9), p({r(u"last"), obj(NoteRef{{3}, false})}),
              story(StoryKind::Footnote, p(u"a note that goes over two lines")),
              story(StoryKind::Footnote, p(u"short"))),
          two);
}

TEST_CASE("golden pages: a merged cell with a footnote and a picture that goes over the end of a page") {
    const auto merged = [](VerticalMerge merge, Cell inside) {
        return with(only(&CellProps::verticalMerge, merge), std::move(inside));
    };
    // The picture is in the part on the second page, and so is the note of its line. The first has its own.
    Paragraph beside =
        p({obj(floated(30, 25)), r(u"aaa bbb ccc ddd eee"), obj(NoteRef{{3}, false}), r(u" fff ggg hhh")});
    check("pages-merged-note-float",
          doc(tableOf(ruled(1), {130, 50},
                      row(merged(VerticalMerge::Start,
                                 cell(p({r(u"b1"), obj(NoteRef{{2}, false})}), rows(u'c', 5), beside)),
                          cell(rows(u'x', 5))),
                      row(merged(VerticalMerge::Continue, cell(p())), cell(rows(u'y', 6)))),
              p(u"z1"), story(StoryKind::Footnote, p(u"first")), story(StoryKind::Footnote, p(u"second"))),
          section(200, 110));
}

TEST_CASE("golden pages: balanced columns with a picture and footnotes before a section on the same page") {
    SectionProps two = section(300, 160), one = section(300, 160);
    two.columnCount = 2;
    two.columnSpacing = pt(20);
    two.columnSeparator = true;
    one.start = SectionStart::Continuous;
    Paragraph last = p({r(u"b1\nb2"), obj(NoteRef{{2}, false}), r(u"\nb3\nb4")});
    last.mark.sectionBreak = ref(two);
    check("pages-balanced-note-float",
          doc(p({obj(floated(40, 25)), r(u"aaa bbb ccc ddd eee fff ggg hhh iii jjj kkk")}), last,
              p({r(u"below"), obj(NoteRef{{3}, false})}), story(StoryKind::Footnote, p(u"of the columns")),
              story(StoryKind::Footnote, p(u"of the section below"))),
          one);
}

} // namespace de::test::page_golden
