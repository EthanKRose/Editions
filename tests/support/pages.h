#pragma once

#include "support/boxes.h"
#include "support/fields.h"
#include "support/layout.h"

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Documents for tests of pages.
namespace de::test {

// Pages with a body of 100 by 50 points, which with FakeShaper holds 5 lines of 20 letters.
inline SectionProps section(double width = 100, double height = 50) {
    SectionProps result;
    result.pageWidth = pt(width + 20);
    result.pageHeight = pt(height + 30);
    result.marginLeft = result.marginRight = pt(10);
    result.marginTop = pt(10);
    result.marginBottom = pt(20);
    return result;
}

template <class... Parts> Document pages(Parts... parts) {
    Document result = doc(std::move(parts)...);
    result.finalSection = ref(section());
    return result;
}

// A paragraph with this many lines.
inline Paragraph rows(int count, ParagraphProps props = {}) {
    std::u16string text = u"x";
    for (int i = 1; i < count; ++i)
        text += u"\nx";
    return with(std::move(props), p(text));
}

// The paragraph with a change to the direct properties of each run, `change(RunProps&)`.
template <class Change> Paragraph withRuns(Paragraph paragraph, const Change& change) {
    std::vector<Run> runs;
    for (Run run : paragraph.runs) {
        RunProps props = *run.props;
        change(props);
        run.props = ref(std::move(props));
        if (!runs.empty() && sameAttributes(runs.back(), run))
            runs.pop_back();
        runs.push_back(std::move(run));
    }
    paragraph.runs = std::move(runs);
    return paragraph;
}

// The paragraph with all of its text and its mark hidden, so that it takes no line.
inline Paragraph hidden(Paragraph paragraph) {
    const auto hide = [](RunProps& props) { props.hidden = true; };
    RunProps mark = *paragraph.mark.props;
    hide(mark);
    paragraph.mark.props = ref(std::move(mark));
    return withRuns(std::move(paragraph), hide);
}

// Gives text one of the looks that change its letters or what is behind them.
inline void relook(RunProps& props, std::mt19937& random) {
    switch (random() % 5) {
    case 0:
        props.caps = true;
        break;
    case 1:
        props.smallCaps = true;
        break;
    case 2:
        props.scalePercent = random() % 2 == 0 ? 50 : 200;
        break;
    case 3:
        props.kerningFrom = pt(1);
        break;
    default:
        props.shading = filled();
        break;
    }
}

// Gives a paragraph borders, shading, an indent or a leader, of so few kinds that neighbours are often equal,
// or takes them away.
inline void redress(ParagraphProps& props, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const std::size_t kind = pick(5);
    if (kind == 0) {
        props = boxed(props);
        props.borderBetween = pick(2) == 0 ? std::optional(line(BorderStyle::Double)) : std::nullopt;
    } else if (kind == 1) {
        props.shading =
            pick(3) == 0 ? std::nullopt : std::optional(filled(pick(2) == 0 ? 0xFFFF00 : 0xFF00FF));
    } else if (kind == 2) {
        props.indentStart = pick(2) == 0 ? std::nullopt : std::optional(pt(6));
    } else if (kind == 3) {
        props.tabs = std::vector<TabStop>{{pt(30), TabKind::Start, TabLeader::Dot}}; // also behind a label
    } else {
        props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = props.borderBetween = {};
    }
}

// Aligns or indents a paragraph in another way, or not at all: on that depends whether its lines may stay
// when the column gets wider.
inline void realign(ParagraphProps& props, std::mt19937& random) {
    const auto points = [&random](std::uint32_t count, double least) {
        return pt(static_cast<double>(random() % count) + least);
    };
    static constexpr Alignment kinds[] = {Alignment::Center, Alignment::End, Alignment::Justify};
    props.alignment = {};
    props.rightToLeft = {};
    props.indentStart = props.indentEnd = props.indentFirstLine = {};
    switch (random() % 6) {
    case 0:
        props.alignment = kinds[random() % 3];
        break;
    case 1:
        props.rightToLeft = true;
        break;
    case 2:
        props.indentStart = points(12, -4);
        break;
    case 3:
        props.indentEnd = points(9, 0);
        break;
    case 4:
        props.indentFirstLine = points(20, -8);
        break;
    default:
        break;
    }
}

// Gives paragraphs properties that matter for pages, more text, breaks and pictures, and all sections small
// pages of several sizes.
inline Document withLayout(Document document, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const bool isBoxed = pick(2) == 0;             // so that boxes of many paragraphs are not rare,
    const bool isOneBox = isBoxed && pick(2) == 0; // nor those with hidden ones in them
    const auto section = [&] {
        static constexpr double sizes[] = {3, 40, 75, 130};
        SectionProps result;
        result.pageWidth = pt(sizes[pick(4)] + 20);
        result.pageHeight = pt(sizes[isOneBox ? 3 : pick(4)] + 20);
        result.marginLeft = result.marginRight = result.marginTop = result.marginBottom = pt(10);
        return ref(result);
    };
    Story story = *document.stories->body();
    if (isOneBox) {
        std::vector<Block> row; // of neighbours, which random documents rarely have
        for (std::uint64_t i = 0; i < 8; ++i) {
            Paragraph each = p(u"box");
            each.id = {1'000'000 + i};
            row.push_back(block(std::move(each)));
        }
        story.blocks = story.blocks.insert(0, row);
        document = withStory(document, story);
    }
    for (const auto& [id, paragraph] : paragraphsOf(document))
        story.blocks = withParagraph(story.blocks, id, [&](Paragraph& changed) {
            ParagraphProps props = *changed.props;
            const auto maybe = [&](std::size_t one) { return pick(one) == 0; };
            if (maybe(2))
                props.widowControl = true;
            if (maybe(3))
                props.keepWithNext = true;
            if (maybe(4))
                props.keepLinesTogether = true;
            if (maybe(12))
                props.pageBreakBefore = true;
            if (maybe(3))
                props.spaceBefore = pt(static_cast<double>(pick(30)));
            if (maybe(3))
                props.spaceAfter = pt(static_cast<double>(pick(30)));
            if (maybe(4))
                props.contextualSpacing = true;
            if (isBoxed)
                props = boxed(props);
            for (int i = 0; i < 2; ++i)
                if (!isBoxed || maybe(isOneBox ? 16 : 4))
                    redress(props, random);
            changed.props = ref(props);
            std::vector<Piece> pieces;
            for (std::size_t count = pick(5); count > 0; --count) {
                if (maybe(8))
                    pieces.push_back(obj(Break{}));
                else if (maybe(8))
                    pieces.push_back(
                        obj(Image{{}, 0, 0, pt(20), pt(static_cast<double>(pick(60))), {}, {}, {}, {}}));
                else
                    pieces.push_back(r(std::u16string(pick(30), u'x') + u" yy\tz \n"));
            }
            const InlineSlice added = slice(pieces);
            const auto length = static_cast<std::uint32_t>(changed.text.size());
            for (Run run : added.runs) {
                run.end += length;
                if (!changed.runs.empty() && sameAttributes(changed.runs.back(), run))
                    changed.runs.pop_back();
                changed.runs.push_back(run);
            }
            changed.text += added.text;
            changed.objects.insert(changed.objects.end(), added.objects.begin(), added.objects.end());
            if (changed.mark.sectionBreak)
                changed.mark.sectionBreak = section();
            changed = withRuns(changed, [&](RunProps& look) {
                if (maybe(3))
                    relook(look, random);
            });
            if (maybe(isOneBox ? 2 : 5))
                changed = hidden(changed);
        });
    document = withStory(document, std::move(story));
    document.finalSection = section();
    return document;
}

} // namespace de::test
