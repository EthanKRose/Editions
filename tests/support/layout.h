#pragma once

#include "layout/line_breaker.h"
#include "support/build.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Helpers for tests of lines and pages.
namespace de::test {

constexpr Emu pt(double points) { return fromPoints(points); }

// A paragraph with these properties.
inline Paragraph with(ParagraphProps props, Paragraph paragraph) {
    paragraph.props = ref(std::move(props));
    return paragraph;
}

// The lines of one paragraph of a document, worked out from the document as the pages do it.
struct Broken {
    InlineContent content;
    ParagraphLayout layout;
};
inline Broken broken(const Document& document, const Paragraph& paragraph, TextShaper& shaper, Emu width,
                     std::uint32_t fromOffset = 0) {
    StyleResolver resolver;
    const DerivedData derived = computeDerivedData(document);
    Broken result{inlineContent(document, paragraph, derived, RevisionView::AllMarkup, resolver), {}};
    const Ref<ParagraphProps> props = resolver.paragraph(document, paragraph.props);
    const Ref<RunProps> mark = resolver.run(document, paragraph.props, paragraph.mark.props);
    const Ref<RunProps> look = resolver.label(document, paragraph.props, paragraph.mark.props);
    result.layout = breakLines({result.content, *props, *mark, derived.label(paragraph.id), look.get(),
                                document.settings->defaultTabStop},
                               shaper, width, fromOffset);
    return result;
}
// The first paragraph of the body.
inline Broken broken(const Document& document, TextShaper& shaper, Emu width, std::uint32_t fromOffset = 0) {
    return broken(document, get<Paragraph>(body(document), 0), shaper, width, fromOffset);
}

// Where each line begins, and the end of the last one.
inline std::vector<std::uint32_t> startsOf(const ParagraphLayout& layout) {
    std::vector<std::uint32_t> result;
    result.reserve(layout.lines.size() + 1);
    for (const Ref<Line>& line : layout.lines)
        result.push_back(line->begin);
    result.push_back(layout.lines.back()->end);
    return result;
}

} // namespace de::test
