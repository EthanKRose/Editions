#include "platform/qt_text_shaper_parts.h"

#include <QChar>

#include <algorithm>
#include <array>

namespace de::shaping {

namespace {

// Direction and other invisible marks, which rule L1 of the bidirectional algorithm passes over when it looks
// for the spaces at the end of a line.
bool isSkippedAtLineEnd(char16_t c) {
    switch (QChar::direction(c)) {
    case QChar::DirLRE:
    case QChar::DirLRO:
    case QChar::DirRLE:
    case QChar::DirRLO:
    case QChar::DirPDF:
    case QChar::DirLRI:
    case QChar::DirRLI:
    case QChar::DirFSI:
    case QChar::DirPDI:
    case QChar::DirBN:
        return true;
    default:
        return false;
    }
}

} // namespace

LineGlyphs QtTextShaper::line(const ShapedText& text, std::uint32_t begin, std::uint32_t end) {
    const auto& shaped = static_cast<const ShapedParagraph&>(text);
    const auto indexOf = [&](std::uint32_t offset) {
        return static_cast<std::size_t>(
            std::lower_bound(shaped.clusters.begin(), shaped.clusters.end(), offset,
                             [](const Cluster& cluster, std::uint32_t at) { return cluster.begin < at; }) -
            shaped.clusters.begin());
    };
    LineGlyphs result;
    const std::size_t first = indexOf(begin), last = indexOf(end);
    if (first >= last)
        return result;

    // Clusters that look different at the end of a line: the parts of a cut ligature, and a soft hyphen.
    struct Replacement {
        std::size_t first = 0, last = 0;
        std::shared_ptr<const ShapedParagraph> shaped;
    };
    std::array<Replacement, 3> replacements;
    const auto replace = [&](Replacement& part, std::size_t from, std::size_t to, std::u16string_view shown) {
        const Style& style = shaped.styles[shaped.details[from].style];
        const StyledSpan span{0, static_cast<std::uint32_t>(shown.size()), style.font, style.letterSpacing};
        const bool rightToLeft = shaped.runs[shaped.details[from].run].rightToLeft;
        part = {
            from, to,
            shapeParagraph(shown, {&span, 1}, rightToLeft ? Direction::RightToLeft : Direction::LeftToRight)};
    };
    const bool hyphen =
        last < shaped.clusters.size() && shaped.text[shaped.clusters[last - 1].begin] == softHyphen;
    const std::size_t textEnd = hyphen ? last - 1 : last;
    const auto replaceCut = [&](Replacement& part, std::size_t cluster) {
        const std::size_t from = std::max<std::size_t>(shaped.details[cluster].ligature, first);
        const std::size_t to = std::min(shaped.ligatureEnd(cluster), textEnd);
        if (from > shaped.details[cluster].ligature || to < shaped.ligatureEnd(cluster)) {
            const std::size_t at = shaped.clusters[from].begin;
            replace(part, from, to, std::u16string_view(shaped.text).substr(at, shaped.end(to - 1) - at));
        }
    };
    if (first < textEnd)
        replaceCut(replacements[0], first);
    if (textEnd > shaped.ligatureEnd(first))
        replaceCut(replacements[1], textEnd - 1);
    if (hyphen)
        replace(replacements[2], last - 1, last, u"-");

    // From left to right. Spaces at the end stand at the end of the paragraph's direction.
    const bool baseRight = shaped.base == Direction::RightToLeft;
    std::size_t spaces = last;
    for (std::size_t i = hyphen ? first : last; i > first; --i) { // a hyphen is the end of its line
        if (shaped.details[i - 1].space)
            spaces = i - 1;
        else if (!isSkippedAtLineEnd(shaped.text[shaped.clusters[i - 1].begin]))
            break;
    }
    struct Placed {
        std::size_t cluster = 0;
        bool rightToLeft = false;
    };
    std::vector<Placed> order;
    order.reserve(last - first);
    const auto place = [&](std::size_t from, std::size_t to, bool rightToLeft) {
        for (std::size_t i = from; i < to; ++i)
            order.push_back({rightToLeft ? from + to - 1 - i : i, rightToLeft});
    };
    struct Part {
        std::size_t visual = 0, first = 0, last = 0;
        bool rightToLeft = false;
    };
    std::vector<Part> parts;
    for (std::size_t i = first; i < spaces;) {
        const std::uint32_t run = shaped.details[i].run;
        Part part{shaped.runs[run].visual, i, i, shaped.runs[run].rightToLeft};
        while (i < spaces && shaped.details[i].run == run)
            ++i;
        part.last = i;
        parts.push_back(part);
    }
    std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.visual < b.visual; });
    if (baseRight)
        place(spaces, last, true);
    for (const Part& part : parts)
        place(part.first, part.last, part.rightToLeft);
    if (!baseRight)
        place(spaces, last, false);

    for (const Placed& placed : order) {
        const ShapedParagraph* source = &shaped;
        std::size_t i = placed.cluster, offset = 0;
        for (const Replacement& part : replacements) {
            if (part.shaped && i >= part.first && i < part.last) {
                source = part.shaped.get();
                offset = shaped.clusters[part.first].begin;
                i = std::min(i - part.first, source->clusters.size() - 1);
                break;
            }
        }
        const Cluster& cluster = source->clusters[i];
        const ClusterDetails& details = source->details[source->details[i].ligature];
        const auto raise = [&](const FontMetrics& metrics) {
            result.ascent = std::max(result.ascent, metrics.ascent);
            result.descent = std::max(result.descent, metrics.descent);
        };
        if (details.glyphCount == 0)
            raise(source->styles[details.style].metrics);

        // A ligature is drawn from its left end, which is its last cluster in right-to-left text.
        const bool draws = placed.rightToLeft ? source->ligatureEnd(i) == i + 1 : details.ligature == i;
        const auto addSpan = [&](const FontId& font) {
            if (result.visual.empty() || result.visual.back().rightToLeft != placed.rightToLeft ||
                result.visual.back().font != font) {
                result.visual.emplace_back();
                result.visual.back().font = font;
                result.visual.back().rightToLeft = placed.rightToLeft;
            }
        };
        if (details.glyphCount > 0)
            addSpan(source->faces[source->glyphs[details.firstGlyph].face].id);
        if (!result.visual.empty())
            result.visual.back().advance += cluster.advance;
        for (std::size_t g = details.firstGlyph; draws && g < details.firstGlyph + details.glyphCount; ++g) {
            const Glyph& glyph = source->glyphs[g];
            addSpan(source->faces[glyph.face].id);
            raise(source->faces[glyph.face].metrics);
            GlyphSpan& span = result.visual.back();
            span.glyphs.push_back(glyph.id);
            span.positions.push_back({result.width + glyph.offset.x, glyph.offset.y});
            span.clusters.push_back(
                static_cast<std::uint32_t>(offset + source->clusters[details.ligature].begin));
        }
        result.clusters.push_back({shaped.clusters[placed.cluster].begin, result.width, placed.rightToLeft});
        result.width += cluster.advance;
    }
    return result;
}

} // namespace de::shaping
