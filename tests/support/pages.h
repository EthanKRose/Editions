#pragma once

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

// The paragraph with all of its text and its mark hidden, so that it takes no line.
inline Paragraph hidden(Paragraph paragraph) {
    std::vector<Run> runs;
    for (Run run : paragraph.runs) {
        RunProps props = *run.props;
        props.hidden = true;
        run.props = ref(std::move(props));
        if (!runs.empty() && sameAttributes(runs.back(), run))
            runs.pop_back();
        runs.push_back(std::move(run));
    }
    paragraph.runs = std::move(runs);
    RunProps mark = *paragraph.mark.props;
    mark.hidden = true;
    paragraph.mark.props = ref(std::move(mark));
    return paragraph;
}

// Gives paragraphs properties that matter for pages, more text, breaks and pictures, and all sections small
// pages of several sizes.
inline Document withLayout(Document document, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const auto section = [&] {
        static constexpr double sizes[] = {3, 40, 75, 130};
        SectionProps result;
        result.pageWidth = pt(sizes[pick(4)] + 20);
        result.pageHeight = pt(sizes[pick(4)] + 20);
        result.marginLeft = result.marginRight = result.marginTop = result.marginBottom = pt(10);
        return ref(result);
    };
    Story story = *document.stories->body();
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
            if (maybe(5))
                changed = hidden(changed);
        });
    document = withStory(document, std::move(story));
    document.finalSection = section();
    return document;
}

} // namespace de::test
