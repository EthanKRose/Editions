#pragma once

#include "layout/placed_floats.h"
#include "support/build.h"
#include "support/headers.h"
#include "support/layout.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Pictures in the line and beside the text, with lengths in points.
namespace de::test {

inline Image picture(double width, double height) {
    Image result;
    result.width = pt(width);
    result.height = pt(height);
    return result;
}
inline Piece image(double width, double height) { return obj(picture(width, height)); }

// Beside the text, at this place from the column and the paragraph.
inline Image floated(double width, double height, WrapMode wrap = WrapMode::Square, double x = 0,
                     double y = 0) {
    Image result = picture(width, height);
    FloatLayout layout;
    layout.wrap = wrap;
    layout.horizontal.offset = pt(x);
    layout.vertical.offset = pt(y);
    result.layout = layout;
    return result;
}
// The same picture after `change` of its layout.
template <class Change> Image relaid(Image image, const Change& change) {
    FloatLayout layout = image.layout.value_or(FloatLayout());
    change(layout);
    image.layout = layout;
    return image;
}
inline Piece floating(double width, double height, WrapMode wrap = WrapMode::Square, double x = 0,
                      double y = 0) {
    return obj(floated(width, height, wrap, x, y));
}

// ---- At random ----

inline Image randomFloat(std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const auto points = [&](std::size_t count, double least) {
        return static_cast<double>(pick(count)) + least;
    };
    static constexpr WrapMode modes[] = {WrapMode::Square,  WrapMode::Square, WrapMode::Tight,
                                         WrapMode::Through, WrapMode::Square, WrapMode::TopAndBottom,
                                         WrapMode::InFront, WrapMode::Behind};
    const bool isLarge = pick(12) == 0;
    Image result = floated(points(isLarge ? 500 : 90, 1), points(isLarge ? 300 : 50, 1), modes[pick(8)],
                           points(260, -30), points(60, -30));
    FloatLayout layout = result.layout.value_or(FloatLayout());
    layout.side = static_cast<WrapSide>(pick(4));
    if (pick(3) == 0) {
        layout.horizontal.origin = static_cast<FloatOrigin>(pick(6));
        layout.vertical.origin = static_cast<FloatOrigin>(pick(6));
    }
    if (pick(5) == 0)
        layout.horizontal.alignment = static_cast<FloatAlignment>(pick(5));
    if (pick(8) == 0)
        layout.vertical.alignment = static_cast<FloatAlignment>(pick(5));
    if (pick(2) == 0) {
        layout.distanceLeft = layout.distanceRight = pt(points(10, 0));
        layout.distanceTop = pt(points(5, 0));
        layout.distanceBottom = pt(points(5, 0));
    }
    layout.stackOrder = static_cast<std::uint32_t>(pick(5));
    result.layout = layout;
    return result;
}

// The paragraph with a float before or behind its text.
inline void addFloat(Paragraph& paragraph, bool isFirst, std::mt19937& random) {
    const Paragraph made = p({obj(randomFloat(random))});
    if (isFirst) {
        for (Run& run : paragraph.runs)
            ++run.end;
        paragraph.runs.insert(paragraph.runs.begin(), made.runs.front());
        if (paragraph.runs.size() > 1 && sameAttributes(paragraph.runs[0], paragraph.runs[1]))
            paragraph.runs.erase(paragraph.runs.begin());
        paragraph.text = made.text + paragraph.text;
        paragraph.objects.insert(paragraph.objects.begin(), made.objects.front());
    } else {
        Run run = made.runs.front();
        run.end += static_cast<std::uint32_t>(paragraph.text.size());
        if (!paragraph.runs.empty() && sameAttributes(paragraph.runs.back(), run))
            paragraph.runs.pop_back();
        paragraph.runs.push_back(run);
        paragraph.text += made.text;
        paragraph.objects.push_back(made.objects.front());
    }
}

// The document with other floats, or fewer: in `share` of its paragraphs, but no more than the text can go
// around in a short time.
inline Document withRandomFloats(const Document& document, std::size_t share, std::mt19937& random) {
    BlockList list = body(document);
    std::size_t left = 12;
    for (const auto& [id, paragraph] : paragraphsOf(document)) {
        const bool hasFloat = std::ranges::any_of(paragraph->objects, [](const InlineObject& object) {
            const auto* image = std::get_if<Ref<Image>>(&object);
            return image && (*image)->layout;
        });
        if (left == 0 || random() % share != 0)
            continue;
        --left;
        const std::size_t kind = random() % (hasFloat ? 4 : 2);
        list = withParagraph(list, id, [&](Paragraph& each) {
            if (kind < 2) {
                addFloat(each, kind == 0, random);
                return;
            }
            for (InlineObject& object : each.objects)
                if (const auto* image = std::get_if<Ref<Image>>(&object); image && (*image)->layout)
                    object = ref(randomFloat(random));
        });
    }
    return withBody(document, list);
}

// Pages on which text has room beside floats.
inline Document onWidePages(const Document& document, std::mt19937& random) {
    return withSections(document, [&random](SectionProps& each) {
        static constexpr double widths[] = {130, 220, 330}, heights[] = {90, 160, 240};
        each.pageWidth = pt(widths[random() % 3]);
        each.pageHeight = pt(heights[random() % 3]);
    });
}

// ---- The rules ----

// What is wrong with the floats of these pages, or nothing: each is there once, on the page unless it is
// larger, and not behind its place in the text; it is on a page before that only if it is why its
// line has no room there; and no letter outside of tables is where one keeps text away, if the page has no
// more floats than it can begin again for.
class FloatsCheck {
public:
    explicit FloatsCheck(const LayoutState& state) : state_(state) {}

    std::string problem() {
        std::map<FloatId, std::size_t> places; // the page with the place in the text
        if (!isWhole())
            return "a paragraph is not there once, line by line";
        for (std::size_t i = 0; i < state_.pages.size(); ++i)
            for (const PlacedFragment& item : state_.pages[i]->items)
                for (const PlacedLine& line : item.fragment->lines)
                    for (const LinePart& part : line.line->parts)
                        if (part.kind == LinePart::Kind::Anchor && isOnce(item))
                            places[{item.fragment->block, part.begin}] = i;
        std::size_t found = 0;
        for (std::size_t i = 0; i < state_.pages.size(); ++i) {
            const PageLayout& page = *state_.pages[i];
            const std::string where = " on page " + std::to_string(i);
            std::vector<Exclusion> room;
            for (const PlacedFloat& each : page.floats) {
                const Rect& rect = each.rect;
                if (rect.x < 0 || rect.y < 0 || (rect.x > 0 && rect.x + rect.width > page.width) ||
                    (rect.y > 0 && rect.y + rect.height > page.height))
                    return "a float reaches out of the page" + where;
                if (each.cell == noCell && each.region == RegionKind::Body && takesRoom(*each.image))
                    room.push_back(exclusionOf(*each.image, rect));
                if (!isOnce(each))
                    continue;
                ++found;
                const auto place = places.find(each.id);
                if (place == places.end())
                    return "a float is there twice, or from nowhere" + where;
                if (place->second < i)
                    return "a float is behind its place" + where;
                if (place->second > i) {
                    ++count;
                    if (isJudged(page, each) && pageWithout(each.id.block, each.id.offset) > i)
                        return "a float is not with its place, for which there is no room anyway" + where;
                }
                places.erase(place);
            }
            if (room.size() <= PageFloats::mostRestarts && isOverText(page, room))
                return "text is over a float" + where;
        }
        all += found;
        return places.empty() ? "" : "a float is missing";
    }

    std::size_t all = 0, count = 0; // those that are on a page before that of their place

private:
    // Not in a header, footer or repeated row, which are on many pages.
    template <class Item> static bool isOnce(const Item& item) {
        return (item.region == RegionKind::Body || item.region == RegionKind::Note) && !item.isRepeated;
    }
    // Whether only the float itself can be why its line is not on the page. So can others of its paragraph
    // be, also on pages before, and notes of its section that lift those of a section above it: these
    // can be gone to the next page for the float.
    bool isJudged(const PageLayout& page, const PlacedFloat& placed) const {
        const auto leafOf = [this](BlockId block) {
            return std::ranges::find(state_.leaves->all, block, &Leaf::id);
        };
        const auto leaf = leafOf(placed.id.block);
        const auto isFloating = [](const InlineObject& object) {
            const auto* image = std::get_if<Ref<Image>>(&object);
            return image && (*image)->layout;
        };
        return placed.cell == noCell && placed.region == RegionKind::Body &&
               std::ranges::count_if((*leaf->paragraph)->objects, isFloating) == 1 &&
               ((page.notes.empty() && page.end.notes.isEmpty() && !page.items.empty()) ||
                leaf->section == leafOf(page.start.block)->section);
    }
    // The page of this place in a paragraph if no float outside of tables takes room of that paragraph and of
    // those behind it.
    std::size_t pageWithout(BlockId block, std::uint32_t offset) const {
        BlockList list = body(state_.document);
        bool isBehind = false;
        for (const Leaf& leaf : state_.leaves->all) {
            isBehind = isBehind || leaf.id() == block;
            if (!isBehind || !leaf.paragraph || leaf.place.table)
                continue;
            list = withParagraph(list, leaf.id(), [](Paragraph& each) {
                for (InlineObject& object : each.objects)
                    if (const auto* image = std::get_if<Ref<Image>>(&object); image && (*image)->layout)
                        object = ref(relaid(**image, [](FloatLayout& to) { to.wrap = WrapMode::InFront; }));
            });
        }
        FakeShaper shaper; // and with the same page numbers
        const LayoutState other = layoutAll(withBody(state_.document, list), state_.derived, shaper);
        for (std::size_t i = 0; i < other.pages.size(); ++i)
            for (const PlacedFragment& item : other.pages[i]->items)
                for (const PlacedLine& line : item.fragment->lines)
                    if (item.fragment->block == block && isOnce(item) && line.line->end > offset)
                        return i;
        return other.pages.size();
    }
    // Of the paragraphs outside of tables.
    bool isWhole() const {
        std::map<BlockId, std::uint32_t> ends;
        for (const Ref<PageLayout>& page : state_.pages)
            for (const PlacedFragment& item : page->items) {
                if (item.region != RegionKind::Body || item.cell != noCell || !item.fragment->content)
                    continue;
                std::uint32_t& end = ends[item.fragment->block];
                for (const PlacedLine& line : item.fragment->lines) {
                    if (line.line->begin != end)
                        return false;
                    end = line.line->end;
                }
            }
        for (const Ref<PageLayout>& page : state_.pages)
            for (const PlacedFragment& item : page->items)
                if (item.region == RegionKind::Body && item.cell == noCell && item.fragment->content &&
                    ends[item.fragment->block] != item.fragment->content->text.size())
                    return false;
        return true;
    }
    static bool isOverText(const PageLayout& page, const std::vector<Exclusion>& floats) {
        for (const PlacedFragment& item : page.items) {
            if (item.region != RegionKind::Body || item.cell != noCell || !item.fragment->content)
                continue;
            for (const PlacedLine& line : item.fragment->lines)
                for (const LinePart& part : line.line->parts) {
                    const std::vector<PlacedCluster>& clusters = part.glyphs.clusters;
                    for (std::size_t i = 0; i < clusters.size() && part.kind == LinePart::Kind::Text; ++i) {
                        const char16_t c = item.fragment->content->text[clusters[i].begin];
                        const Emu left = item.origin.x + part.x + clusters[i].x;
                        const Emu right = item.origin.x + part.x +
                                          (i + 1 < clusters.size() ? clusters[i + 1].x : part.width);
                        const LineRoom room{floats, 0, 0};
                        if (left < item.origin.x || right > item.origin.x + item.width)
                            continue; // one that has no room in its column reaches out of it
                        if (c != u' ' && room.below(item.origin.y + line.y, line.line->height, left, right))
                            return true;
                    }
                }
        }
        return false;
    }

    const LayoutState& state_;
};

} // namespace de::test
