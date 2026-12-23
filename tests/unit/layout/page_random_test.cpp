#include "layout/page_builder.h"

#include "property/start_document.h"
#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/layout.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Checks the pages of random documents against the rules, worked out again from the document.

using namespace de;
using namespace de::test;

namespace {

// Gives paragraphs properties that matter for pages, more text, breaks and pictures, and all sections small
// pages of several sizes.
Document withLayout(Document document, std::mt19937& random) {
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
                changed.runs.push_back(run);
            }
            changed.text += added.text;
            changed.objects.insert(changed.objects.end(), added.objects.begin(), added.objects.end());
            if (changed.mark.sectionBreak)
                changed.mark.sectionBreak = section();
        });
    document = withStory(document, std::move(story));
    document.finalSection = section();
    return document;
}

// What must be on the pages: every paragraph and opaque block of the body, in order.
struct Leaf {
    BlockId block;
    Ref<Paragraph> paragraph; // null: an opaque block
    Ref<ParagraphProps> props;
    bool startsPage = false; // the first of a section, or with a break before
};
std::vector<Leaf> leavesOf(const Document& document) {
    std::vector<Leaf> result;
    bool isNewSection = false;
    // The styles of tables hold nothing for paragraphs that counts here.
    StyleResolver resolver;
    eachNode(body(document), [&]([[maybe_unused]] const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
            const Ref<ParagraphProps> props = resolver.paragraph(document, node->props);
            result.push_back({node->id, node, props, isNewSection || props->pageBreakBefore.value()});
            isNewSection = node->mark.sectionBreak != nullptr;
        } else if constexpr (std::is_same_v<decltype(node), const Ref<OpaqueBlock>&>) {
            result.push_back({node->id, nullptr, nullptr, isNewSection});
            isNewSection = false;
        }
    });
    return result;
}

// A line with what it belongs to.
struct Shown {
    std::size_t page = 0, leaf = 0, index = 0, count = 0; // of the lines of the leaf
    const Line* line = nullptr;
    Emu top = 0;
};

std::vector<Shown> linesOf(const LayoutState& state, const std::vector<Leaf>& leaves) {
    std::vector<Shown> result;
    std::size_t leaf = 0;
    for (std::size_t page = 0; page < state.pages.size(); ++page)
        for (const PlacedFragment& item : state.pages[page]->items) {
            const bool isSame = !result.empty() && leaves[leaf].block == item.fragment->block;
            if (!result.empty() && !isSame)
                ++leaf;
            REQUIRE(leaf < leaves.size());
            REQUIRE(leaves[leaf].block == item.fragment->block); // in order, none left out
            REQUIRE_FALSE(item.fragment->lines.empty());
            for (const PlacedLine& line : item.fragment->lines)
                result.push_back({page, leaf, isSame ? result.back().index + 1 : 0, 0, line.line.get(),
                                  item.origin.y + line.y});
            // The first ones above have the index of their fragment; count on from there.
            for (std::size_t i = result.size() - item.fragment->lines.size() + 1; i < result.size(); ++i)
                result[i].index = result[i - 1].index + 1;
        }
    REQUIRE(leaf + 1 == leaves.size());
    std::size_t count = 0;
    for (std::size_t i = result.size(); i > 0; --i) {
        count = i == result.size() || result[i].leaf != result[i - 1].leaf ? result[i - 1].index + 1 : count;
        result[i - 1].count = count;
    }
    return result;
}

// Each character is on exactly one line, and in one part of it unless it is a break.
void checkText(const std::vector<Shown>& lines, const std::vector<Leaf>& leaves, const Document& document) {
    const DerivedData derived = computeDerivedData(document);
    StyleResolver resolver;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& line = *lines[i].line;
        const Leaf& leaf = leaves[lines[i].leaf];
        if (!leaf.paragraph) {
            REQUIRE(lines[i].count == 1);
            continue;
        }
        REQUIRE(line.begin == (lines[i].index == 0 ? 0 : lines[i - 1].line->end));
        const InlineContent content =
            inlineContent(document, *leaf.paragraph, derived, RevisionView::AllMarkup, resolver);
        if (lines[i].index + 1 == lines[i].count)
            REQUIRE(line.end == content.text.size());
        std::vector<LinePart> parts;
        std::ranges::copy_if(line.parts, std::back_inserter(parts),
                             [](const LinePart& part) { return part.kind != LinePart::Kind::Label; });
        std::ranges::sort(parts, {}, &LinePart::begin);
        std::uint32_t at = line.begin;
        for (const LinePart& part : parts) {
            REQUIRE(part.begin == at);
            at = part.end;
        }
        const bool endsWithBreak = at < line.end && (content.text[at] == u'\n' || line.endsPage);
        REQUIRE(at + (endsWithBreak ? 1 : 0) == line.end);
        REQUIRE((line.end > line.begin || content.text.empty() || line.begin == content.text.size()));
    }
}

// Whether the rules let a page end before this line. It is not the first one of all.
bool mayBreak(const std::vector<Shown>& lines, std::size_t at, const std::vector<Leaf>& leaves) {
    const Shown& line = lines[at];
    if (line.index == 0) {
        const Ref<ParagraphProps>& above = leaves[line.leaf - 1].props;
        return !above || !above->keepWithNext.value_or(false);
    }
    const ParagraphProps& props = *leaves[line.leaf].props;
    return !props.keepLinesTogether.value_or(false) &&
           (!props.widowControl.value_or(false) || (line.index != 1 && line.index + 1 != line.count));
}

void checkPageEnds(const LayoutState& state, const std::vector<Shown>& lines,
                   const std::vector<Leaf>& leaves) {
    for (std::size_t i = 1; i < lines.size(); ++i) {
        const Shown &above = lines[i - 1], &line = lines[i];
        const bool mustBreak = above.line->endsPage || (line.index == 0 && leaves[line.leaf].startsPage);
        INFO("line " << i << " on page " << line.page);
        if (line.page == above.page) {
            REQUIRE_FALSE(mustBreak);
            REQUIRE(line.top >= above.top + above.line->height);
            continue;
        }
        REQUIRE(line.page == above.page + 1);
        REQUIRE(state.pages[line.page]->start.isAfterBreak == mustBreak);
        if (mustBreak || mayBreak(lines, i, leaves))
            continue;
        // Broken where it is not allowed: then it was allowed nowhere on that page.
        for (std::size_t j = i - 1; j > 0 && lines[j - 1].page == above.page; --j)
            REQUIRE_FALSE(mayBreak(lines, j, leaves));
    }
}

} // namespace

TEST_CASE("the pages of random documents have all text in order and keep to the rules") {
    std::size_t pages = 0, unbroken = 0;
    for (std::uint32_t seed = 1; seed <= 300; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const Document document = withLayout(property::startDocument(seed), random);
        FakeShaper shaper;
        const LayoutState state = layoutAll(document, computeDerivedData(document), shaper);
        const std::vector<Leaf> leaves = leavesOf(document);
        const std::vector<Shown> lines = linesOf(state, leaves);
        checkText(lines, leaves, document);
        checkPageEnds(state, lines, leaves);
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const Rect& page = state.pages[lines[i].page]->body.rect;
            const bool isAlone = (i == 0 || lines[i - 1].page != lines[i].page) &&
                                 (i + 1 == lines.size() || lines[i + 1].page != lines[i].page);
            REQUIRE((isAlone || lines[i].top + lines[i].line->height <= page.y + page.height));
        }
        for (std::size_t i = 0; i < state.pages.size(); ++i) {
            const PageLayout& page = *state.pages[i];
            const PlacedFragment& first = page.items.at(0);
            REQUIRE(page.start.block == first.fragment->block);
            REQUIRE(page.start.offset == first.fragment->lines[0].line->begin);
            if (i > 0)
                REQUIRE(state.pages[i - 1]->end == page.start);
        }
        pages += state.pages.size();
        unbroken += leaves.size();
    }
    CHECK(pages > 3000);
    CHECK(unbroken > 1000);
}
