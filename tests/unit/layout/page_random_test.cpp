#include "layout/page_builder.h"

#include "property/start_document.h"
#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/pages.h"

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

// What must be on the pages: every paragraph and opaque block of the body, in order, but no paragraph that is
// all hidden, unless there is no other: then the last one.
struct ExpectedLeaf {
    BlockId block;
    Ref<Paragraph> paragraph; // null: an opaque block
    Ref<ParagraphProps> props;
    bool startsPage = false; // the first of a section, or with a break before
};
std::vector<ExpectedLeaf> leavesOf(const Document& document) {
    std::vector<ExpectedLeaf> result;
    bool isNewSection = false, hasText = false;
    const DerivedData derived = computeDerivedData(document);
    std::optional<ExpectedLeaf> lastHidden;
    // The styles of tables hold nothing for paragraphs that counts here.
    StyleResolver resolver;
    eachNode(body(document), [&]([[maybe_unused]] const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
            const Ref<ParagraphProps> props = resolver.paragraph(document, node->props);
            const ExpectedLeaf leaf{node->id, node, props, isNewSection || props->pageBreakBefore.value()};
            if (resolver.run(document, node->props, node->mark.props)->hidden.value() &&
                inlineContent(document, *node, derived, RevisionView::AllMarkup, resolver).text.empty()) {
                lastHidden = leaf;
                isNewSection = isNewSection || node->mark.sectionBreak;
                return;
            }
            result.push_back(leaf);
            hasText = true;
            isNewSection = node->mark.sectionBreak != nullptr;
        } else if constexpr (std::is_same_v<decltype(node), const Ref<OpaqueBlock>&>) {
            result.push_back({node->id, nullptr, nullptr, isNewSection});
            isNewSection = false;
        }
    });
    if (!hasText && lastHidden)
        result.push_back(*lastHidden);
    return result;
}

// A line with what it belongs to.
struct Shown {
    std::size_t page = 0, leaf = 0, index = 0, count = 0; // of the lines of the leaf
    const Line* line = nullptr;
    Emu top = 0;
};

std::vector<Shown> linesOf(const LayoutState& state, const std::vector<ExpectedLeaf>& leaves) {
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
void checkText(const std::vector<Shown>& lines, const std::vector<ExpectedLeaf>& leaves,
               const Document& document) {
    const DerivedData derived = computeDerivedData(document);
    StyleResolver resolver;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& line = *lines[i].line;
        const ExpectedLeaf& leaf = leaves[lines[i].leaf];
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
bool mayBreak(const std::vector<Shown>& lines, std::size_t at, const std::vector<ExpectedLeaf>& leaves) {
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
                   const std::vector<ExpectedLeaf>& leaves) {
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

struct Joined {
    std::size_t all = 0, overHidden = 0; // those with a hidden paragraph between them
};

// Each part of a box goes around its lines, and meets the parts above and below of the same box.
Joined checkBoxes(const LayoutState& state) {
    Joined joined;
    const auto leafOf = [&state](const PlacedFragment& item) {
        return std::ranges::find(state.leaves->all, item.fragment->block, &Leaf::id);
    };
    for (const Ref<PageLayout>& page : state.pages) {
        std::optional<ParagraphBox> above; // of the fragment before
        Emu aboveEnd = 0;
        Border aboveBottom;
        for (std::size_t i = 0; i < page->items.size(); ++i) {
            const PlacedFragment& item = page->items[i];
            const Fragment& shown = *item.fragment;
            REQUIRE(shown.box.has_value() == (shown.props && hasBox(*shown.props)));
            if (!shown.box) {
                above.reset();
                continue;
            }
            const ParagraphBox& box = *shown.box;
            const Emu top = item.origin.y + box.rect.y, end = top + box.rect.height;
            const PlacedLine& last = shown.lines.back();
            REQUIRE(top <= item.origin.y);
            REQUIRE(end >= item.origin.y + last.y + last.line->height);
            if (i == 0) {
                REQUIRE(box.goesOn == (page->start.isInBox || page->start.offset > 0));
                REQUIRE((!box.goesOn || top == page->body.rect.y));
            } else if (!above) {
                REQUIRE_FALSE(box.goesOn);
            } else if (box.goesOn) {
                REQUIRE(aboveEnd == top);
                REQUIRE(above->bottom == Border{});
                REQUIRE((above->rect.x == box.rect.x && above->rect.width == box.rect.width));
                REQUIRE((above->left == box.left && above->right == box.right));
                ++joined.all;
                joined.overHidden += leafOf(item) - leafOf(page->items[i - 1]) > 1 ? 1U : 0U;
            } else {
                REQUIRE(aboveEnd <= top);
                REQUIRE(above->bottom == aboveBottom);
            }
            above = box;
            aboveEnd = end;
            aboveBottom = shown.props->borderBottom.value_or(Border());
        }
    }
    return joined;
}

} // namespace

TEST_CASE("the pages of random documents have all text in order and keep to the rules") {
    std::size_t pages = 0, unbroken = 0, hidden = 0;
    Joined joined;
    for (std::uint32_t seed = 1; seed <= 300; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const Document document = withLayout(property::startDocument(seed), random);
        FakeShaper shaper;
        const LayoutState state = layoutAll(document, computeDerivedData(document), shaper);
        const std::vector<ExpectedLeaf> leaves = leavesOf(document);
        const std::vector<Shown> lines = linesOf(state, leaves);
        checkText(lines, leaves, document);
        checkPageEnds(state, lines, leaves);
        const Joined here = checkBoxes(state);
        joined.all += here.all;
        joined.overHidden += here.overHidden;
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
        hidden += Leaves(document).all.size() - leaves.size();
    }
    CHECK(pages > 3000);
    CHECK(unbroken > 1000);
    CHECK(hidden > 200);
    CHECK(joined.all > 200);
    CHECK(joined.overHidden > 60);
}
