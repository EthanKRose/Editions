#pragma once

#include "core/text/graphemes.h"
#include "layout/text_shaper.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace de::test {

// A shaper without fonts, whose results are easy to work out by hand. Each grapheme is one glyph (its first
// code unit) and half the font size wide; the ascent is 4/5 of the size and the descent 1/5. A line may break
// after spaces and must break after a newline. Tab, newline and U+FFFC have no width and no glyph.
// Hebrew letters run right to left. Digits after them keep their own order, as in real text; punctuation and
// spaces follow their neighbours. There are no explicit direction marks.
class FakeShaper final : public TextShaper {
public:
    Ref<ShapedText> shape(std::u16string_view text, std::span<const StyledSpan> spans,
                          Direction base) override {
        ++shapings;
        auto shaped = std::make_shared<Shaped>();
        shaped->base = base;
        std::size_t span = 0;
        for (std::size_t at = 0; at < text.size();) {
            const std::size_t next = at + nextGrapheme(text.substr(at), 0); // linear also for flags
            while (span + 1 < spans.size() && spans[span + 1].begin <= at)
                ++span;
            Glyph glyph;
            glyph.code = text[at];
            if (!spans.empty()) {
                glyph.font = {spans[span].font.family, u"Fake", spans[span].font.size, 0};
                glyph.font.stretch = spans[span].font.stretch;
                glyph.spacing = spans[span].letterSpacing;
            }
            Cluster cluster{static_cast<std::uint32_t>(at)};
            if (!silent(glyph.code))
                cluster.advance = glyph.font.size / 2 * glyph.font.stretch / 100 + glyph.spacing;
            if (glyph.code == u'\n')
                cluster.breakAfter = LineBreak::Mandatory;
            else if (glyph.code == u' ' && (next == text.size() || text[next] != u' '))
                cluster.breakAfter = LineBreak::Allowed;
            shaped->clusters.push_back(cluster);
            shaped->glyphs.push_back(std::move(glyph));
            at = next;
        }
        setLevels(*shaped);
        return shaped;
    }

    std::span<const Cluster> clusters(const ShapedText& text) const override {
        return static_cast<const Shaped&>(text).clusters;
    }

    LineGlyphs line(const ShapedText& text, std::uint32_t begin, std::uint32_t end) override {
        const auto& shaped = static_cast<const Shaped&>(text);
        const auto indexOf = [&](std::uint32_t offset) {
            return static_cast<std::size_t>(
                std::ranges::lower_bound(shaped.clusters, offset, {}, &Cluster::begin) -
                shaped.clusters.begin());
        };
        const std::size_t first = indexOf(begin), last = std::max(first, indexOf(end));
        std::vector<std::size_t> order;
        std::vector<int> levels; // from `first` on
        for (std::size_t i = first; i < last; ++i) {
            order.push_back(i);
            levels.push_back(shaped.levels[i]);
        }
        // Spaces at the end of a line stand at the end of the paragraph's direction.
        for (std::size_t i = last; i > first && space(shaped.glyphs[i - 1].code); --i)
            levels[i - 1 - first] = shaped.base == Direction::RightToLeft ? 1 : 0;
        for (int level = 2; level > 0; --level)
            for (auto from = order.begin(); from != order.end();) {
                const auto high = [&](std::size_t i) { return levels[i - first] >= level; };
                from = std::find_if(from, order.end(), high);
                const auto to = std::find_if_not(from, order.end(), high);
                std::reverse(from, to);
                from = to;
            }

        LineGlyphs result;
        for (const std::size_t i : order) {
            const Glyph& glyph = shaped.glyphs[i];
            result.ascent = std::max(result.ascent, glyph.font.size * 4 / 5);
            result.descent = std::max(result.descent, glyph.font.size / 5);
            const bool rightToLeft = levels[i - first] % 2 != 0;
            result.clusters.push_back({shaped.clusters[i].begin, result.width, rightToLeft});
            if (silent(glyph.code))
                continue;
            if (result.visual.empty() || result.visual.back().font != glyph.font ||
                result.visual.back().rightToLeft != rightToLeft) {
                result.visual.emplace_back();
                result.visual.back().font = glyph.font;
                result.visual.back().rightToLeft = rightToLeft;
            }
            GlyphSpan& span = result.visual.back();
            span.glyphs.push_back(glyph.code);
            span.positions.push_back({result.width, 0});
            span.clusters.push_back(shaped.clusters[i].begin);
            span.advance += shaped.clusters[i].advance;
            result.width += shaped.clusters[i].advance;
        }
        return result;
    }

    std::size_t shapings = 0; // how often shape() was called

    FontMetrics metrics(const FontRequest& font) override { return {font.size * 4 / 5, font.size / 5, 0}; }

private:
    struct Glyph {
        FontId font;
        Emu spacing = 0;
        char16_t code = 0;
    };
    struct Shaped final : ShapedText {
        std::vector<Cluster> clusters;
        std::vector<Glyph> glyphs;
        std::vector<int> levels; // of the bidirectional algorithm: odd runs right to left
        Direction base = Direction::LeftToRight;
    };

    static bool space(char16_t c) { return c == u' ' || c == u'\t' || c == u'\n'; }
    static bool silent(char16_t c) { return c == u'\t' || c == u'\n' || c == u'\uFFFC'; }
    static bool hebrew(char16_t c) { return c >= u'\u05D0' && c <= u'\u05EA'; }
    static bool digit(char16_t c) { return c >= u'0' && c <= u'9'; }
    static bool neutral(char16_t c) { return c < u'A' && !digit(c); }

    static void setLevels(Shaped& shaped) {
        const bool baseRight = shaped.base == Direction::RightToLeft;
        const std::size_t count = shaped.glyphs.size();
        shaped.levels.assign(count, baseRight ? 1 : 0);
        bool right = baseRight; // the direction of the last letter
        for (std::size_t i = 0; i < count;) {
            const char16_t code = shaped.glyphs[i].code;
            if (!neutral(code) && code != u'\uFFFC') {
                if (!digit(code))
                    right = hebrew(code);
                shaped.levels[i] = hebrew(code) ? 1 : right || baseRight ? 2 : 0;
                ++i;
                continue;
            }
            std::size_t next = i;
            while (next < count &&
                   (neutral(shaped.glyphs[next].code) || shaped.glyphs[next].code == u'\uFFFC'))
                ++next;
            // Beside neutrals, a digit counts as right to left when it follows Hebrew.
            const bool after = next == count ? baseRight
                                             : hebrew(shaped.glyphs[next].code) ||
                                                   (digit(shaped.glyphs[next].code) && right);
            const int inner = right == after ? (right ? 1 : baseRight ? 2 : 0) : (baseRight ? 1 : 0);
            std::fill(shaped.levels.begin() + static_cast<std::ptrdiff_t>(i),
                      shaped.levels.begin() + static_cast<std::ptrdiff_t>(next), inner);
            i = next;
        }
    }
};

} // namespace de::test
