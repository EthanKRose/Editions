#include "core/text/graphemes.h"
#include "platform/qt_text_shaper_parts.h"

#include <QChar>
#include <QGlyphRun>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QTextCharFormat>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace de::shaping {

namespace {

// Whether Qt joins the code point at the offset with what is before it. It does so with all that extends a
// grapheme, and also with the marks that do not, such as some vowels of Myanmar.
bool joinsBefore(const std::u16string& text, std::size_t offset) {
    const bool isPair = QChar::isHighSurrogate(text[offset]) && offset + 1 < text.size() &&
                        QChar::isLowSurrogate(text[offset + 1]);
    const char32_t c = isPair ? QChar::surrogateToUcs4(text[offset], text[offset + 1]) : text[offset];
    const QChar::Category category = QChar::category(c);
    return category == QChar::Mark_NonSpacing || category == QChar::Mark_SpacingCombining ||
           category == QChar::Mark_Enclosing ||
           nextGrapheme(u'a' + text.substr(offset, isPair ? 2 : 1), 0) > 1;
}

// Letters, marks and punctuation of European scripts. None of them is invisible, unlike joiners and the
// like.
bool alwaysHasGlyph(char16_t c) {
    return (c >= 0x20 && c < 0x590 && c != u'\u034F' && c != softHyphen) || (c >= 0x2010 && c < 0x2028);
}

Emu acrossOf(const FontRequest& font) { return font.size * std::clamp(font.stretch, 1, 600) / 100; }

} // namespace

// Reads the glyphs and widths of all clusters from Qt. Stretching only changes what is measured, not how it
// is shaped, so all lengths along the line are scaled by acrossOf().
void QtTextShaper::measure(ShapedParagraph& shaped, const QString& text) {
    const std::size_t count = shaped.clusters.size();
    if (count == 0)
        return;
    std::vector<double> widths(count, 0.0); // in pixels, of a whole ligature at its first cluster
    std::map<std::tuple<std::size_t, Emu, int, bool, int>, std::uint32_t> faces; // by loaded face and request
    const auto faceFor = [&](std::size_t loaded, const FontRequest& font) {
        const auto [face, added] =
            faces.try_emplace({loaded, font.size, font.weight, font.italic, font.stretch},
                              static_cast<std::uint32_t>(shaped.faces.size()));
        if (added)
            shaped.faces.push_back({{loaded_[loaded].family, loaded_[loaded].style, font.size,
                                     loaded_[loaded].headChecksum, font.weight, font.italic, font.stretch},
                                    scaled(loaded_[loaded], font.size)});
        return face->second;
    };

    QList<QTextLayout::FormatRange> formats;
    for (std::size_t i = 0; i < count;) {
        const std::uint32_t index = shaped.details[i].style;
        QTextLayout::FormatRange range;
        range.start = static_cast<int>(shaped.clusters[i].begin);
        while (i < count && shaped.details[i].style == index)
            ++i;
        range.length = static_cast<int>(shaped.end(i - 1)) - range.start;
        const Style& style = shaped.styles[index];
        range.format.setFont(toFont(style.font, style.letterSpacing == 0));
        formats.push_back(range);
    }
    QTextLayout layout(text, formats.constFirst().format.font());
    layout.setFormats(formats);
    QTextOption option;
    option.setTextDirection(shaped.base == Direction::RightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
    option.setWrapMode(QTextOption::WrapAnywhere);
    layout.setTextOption(option);

    // The width of a part of the text in pixels. Appends its glyphs.
    const auto read = [&](const QTextLine& line, std::size_t from, std::size_t to, const FontRequest& request,
                          double pen, bool& cut) {
        cut = false;
        const Emu size = request.size, across = acrossOf(request);
        const auto runs =
            line.glyphRuns(static_cast<int>(from), static_cast<int>(to - from),
                           QTextLayout::RetrieveGlyphIndexes | QTextLayout::RetrieveGlyphPositions);
        double left = 0, right = 0;
        bool first = true;
        const std::size_t firstGlyph = shaped.glyphs.size();
        for (const QGlyphRun& run : runs) {
            cut = cut || run.flags().testFlag(QGlyphRun::SplitLigature);
            const QList<quint32> ids = run.glyphIndexes();
            const QList<QPointF> positions = run.positions();
            const QRawFont font = run.rawFont();
            const std::size_t loaded = load(font);
            const std::uint32_t face = faceFor(loaded, request);

            // The rectangle holds the exact advances with kerning, but only if they are not zero: then Qt
            // answers with the ink of the glyphs instead.
            double runLeft = positions.constFirst().x(), runRight = runLeft;
            const QList<QPointF> advances =
                font.advancesForGlyphIndexes(ids, QRawFont::SeparateAdvances | QRawFont::UseDesignMetrics);
            if (std::any_of(advances.begin(), advances.end(), [](QPointF a) { return a.x() > 0; })) {
                const QRectF bounds = run.boundingRect();
                runLeft = bounds.left();
                runRight = bounds.right();
            }
            left = first ? runLeft : std::min(left, runLeft);
            right = first ? runRight : std::max(right, runRight);
            first = false;
            for (qsizetype i = 0; i < ids.size(); ++i)
                shaped.glyphs.push_back(
                    {ids[i],
                     face,
                     {scaled(positions[i].x(), across), scaled(positions[i].y() - line.ascent(), size)}});
        }
        for (std::size_t i = firstGlyph; i < shaped.glyphs.size(); ++i)
            shaped.glyphs[i].offset.x += scaled(pen, across) - scaled(left, across);
        return right - left;
    };

    // Reads the clusters from first on, up to the offset end, if they are simple: one run from left to
    // right in one font. Otherwise it changes nothing and returns false. Qt's string indexes are right
    // for such a run.
    const auto readAtOnce = [&](const QTextLine& line, std::size_t first, std::size_t begin,
                                std::size_t end) {
        if (measuring_ != Measuring::Automatic || shaped.base != Direction::LeftToRight || begin >= end ||
            shaped.clusters[first].begin != begin)
            return false;
        // Characters that Qt may leave out would shift the string indexes.
        for (std::size_t at = begin; at < end; ++at)
            if (!alwaysHasGlyph(text[static_cast<qsizetype>(at)].unicode()))
                return false;
        const auto runs =
            line.glyphRuns(static_cast<int>(begin), static_cast<int>(end - begin),
                           QTextLayout::RetrieveGlyphIndexes | QTextLayout::RetrieveGlyphPositions |
                               QTextLayout::RetrieveStringIndexes);
        if (runs.size() != 1 || runs.constFirst().isRightToLeft() ||
            runs.constFirst().flags().testFlag(QGlyphRun::SplitLigature))
            return false;
        const QGlyphRun& run = runs.constFirst();
        const QList<quint32> ids = run.glyphIndexes();
        const QList<QPointF> positions = run.positions();
        const QList<qsizetype> indexes = run.stringIndexes();

        const QRawFont rawFont = run.rawFont();
        const QList<QPointF> advances =
            rawFont.advancesForGlyphIndexes(ids, QRawFont::SeparateAdvances | QRawFont::UseDesignMetrics);

        // A glyph stands at the left end of its cluster, but the font may move it, as some do for
        // kerning. Only behind a glyph that was not moved, and at its plain advance, is a glyph surely
        // not moved either. Elsewhere Qt is asked for the edge of the cluster, which takes longer.
        struct Part {
            std::size_t cluster = 0;
            qsizetype glyph = 0;
            double left = 0;
        };
        std::vector<Part> parts; // clusters with glyphs; one without belongs to the ligature before it
        const QRectF bounds = run.boundingRect();
        double moved = 0;
        qsizetype glyph = 0;
        std::size_t last = first;
        for (; last < count && shaped.clusters[last].begin < end; ++last) {
            const auto clusterEnd = static_cast<qsizetype>(shaped.end(last));
            if (glyph == ids.size() || indexes[glyph] >= clusterEnd) {
                // Letters are a ligature with those before them. A mark behind a tab or a space with a mark
                // can look the same here, but they are none.
                if (parts.empty() || isSilent(shaped.text[shaped.clusters[parts.back().cluster].begin]) ||
                    !QChar::isLetter(shaped.text[shaped.clusters[last].begin]))
                    return false;
                continue;
            }
            const double x = positions[glyph].x();
            if (glyph == 0) {
                moved = x - bounds.left();
            } else if (moved != 0 || glyph - 1 != parts.back().glyph ||
                       std::abs(x - positions[glyph - 1].x() - advances[glyph - 1].x()) > 1.0 / 128) {
                int offset = static_cast<int>(shaped.clusters[last].begin);
                moved = x - line.cursorToX(&offset);
            }
            // The other way places a cluster without width differently.
            if (!parts.empty() && x - moved <= parts.back().left)
                return false;
            parts.push_back({last, glyph, x - moved});
            while (glyph < ids.size() && indexes[glyph] < clusterEnd)
                ++glyph;
        }
        if (parts.empty() || bounds.right() <= parts.back().left || shaped.end(last - 1) != end)
            return false;
        parts.push_back({last, ids.size(), bounds.right()});

        const FontRequest& font = shaped.styles[shaped.details[first].style].font;
        const std::uint32_t face = faceFor(load(rawFont), font);
        const Emu across = acrossOf(font);
        for (std::size_t k = 0; k + 1 < parts.size(); ++k) {
            const Part& part = parts[k];
            ClusterDetails& details = shaped.details[part.cluster];
            details.firstGlyph = static_cast<std::uint32_t>(shaped.glyphs.size());
            for (std::size_t other = part.cluster; other < parts[k + 1].cluster; ++other)
                shaped.details[other].ligature = static_cast<std::uint32_t>(part.cluster);
            if (isSilent(shaped.text[shaped.clusters[part.cluster].begin]))
                continue;
            for (qsizetype g = part.glyph; g < parts[k + 1].glyph; ++g)
                shaped.glyphs.push_back({ids[g],
                                         face,
                                         {scaled(positions[g].x(), across) - scaled(part.left, across),
                                          scaled(positions[g].y() - line.ascent(), font.size)}});
            details.glyphCount = static_cast<std::uint32_t>(shaped.glyphs.size()) - details.firstGlyph;
            widths[part.cluster] = parts[k + 1].left - part.left;
        }
        return true;
    };

    // Clusters that Qt does not measure right in their place: spaces at the end of a line, and a mark behind
    // silent text, which Qt joins with the space that stands for that text.
    std::vector<std::size_t> apart;
    const auto isLoneMark = [&](std::size_t cluster) {
        const std::size_t begin = shaped.clusters[cluster].begin;
        return begin > 0 && isSilent(shaped.text[begin - 1]) && joinsBefore(shaped.text, begin);
    };
    // Some systems give direction marks and joiners an empty glyph, others none.
    const auto dropEmptyGlyphs = [&](std::size_t cluster) {
        if (widths[cluster] == 0 &&
            QChar::category(shaped.text[shaped.clusters[cluster].begin]) == QChar::Other_Format)
            shaped.glyphs.resize(shaped.details[cluster].firstGlyph);
    };
    std::size_t i = 0;
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid() && i < count; line = layout.createLine()) {
        line.setNumColumns(clustersPerLine);
        std::size_t from = static_cast<std::size_t>(line.textStart());
        const std::size_t lineEnd = from + static_cast<std::size_t>(line.textLength());
        std::size_t spaces = lineEnd; // Qt gives no glyphs for spaces at the end of a line
        while (spaces > from && isSpace(text[static_cast<qsizetype>(spaces - 1)].unicode()))
            --spaces;
        if (readAtOnce(line, i, from, spaces)) {
            while (i < count && shaped.clusters[i].begin < spaces)
                ++i;
            from = spaces;
        }
        while (i < count && from < lineEnd) {
            // Qt may end a line inside a cluster, where its Unicode version differs from that of core.
            std::size_t next = i + 1;
            std::size_t to = std::min(shaped.end(i), lineEnd);
            ClusterDetails& details = shaped.details[i];
            const FontRequest& font = shaped.styles[details.style].font;
            if (details.glyphCount == 0)
                details.firstGlyph = static_cast<std::uint32_t>(shaped.glyphs.size());
            if ((from >= spaces && !isSilent(shaped.text[from])) || isLoneMark(i)) {
                if (from == shaped.clusters[i].begin)
                    apart.push_back(i);
            } else if (!isSilent(shaped.text[from])) {
                bool cut = false;
                double width = read(line, from, to, font, widths[i], cut);
                while (cut && next < count && shaped.end(next - 1) == to && to < lineEnd) {
                    to = std::min(shaped.end(next), lineEnd);
                    shaped.details[next].ligature = static_cast<std::uint32_t>(i);
                    ++next;
                    shaped.glyphs.resize(details.firstGlyph);
                    width = read(line, from, to, font, widths[i], cut);
                }
                widths[i] = std::clamp(widths[i] + width, 0.0, maxPixels);
                dropEmptyGlyphs(i);
            }
            details.glyphCount = static_cast<std::uint32_t>(shaped.glyphs.size()) - details.firstGlyph;
            from = to;
            if (shaped.end(next - 1) > to)
                break; // the rest is on the next line
            i = next;
        }
    }
    layout.endLayout();

    // Spaces are measured together with the clusters on both sides, which may be kerned with them.
    std::size_t previous = count;
    QString previousText;
    for (const std::size_t cluster : apart) {
        ClusterDetails& details = shaped.details[cluster];
        const auto neighbour = [&](std::size_t k) {
            return k < count && !isLoneMark(cluster) && shaped.details[k].style == details.style &&
                   shaped.end(k) - shaped.clusters[k].begin <= 8; // long clusters would cost too much
        };
        const std::size_t offset = shaped.clusters[cluster].begin;
        const std::size_t begin =
            cluster > 0 && neighbour(cluster - 1) ? shaped.clusters[cluster - 1].begin : offset;
        const std::size_t end = shaped.end(neighbour(cluster + 1) ? cluster + 1 : cluster);
        const QString part =
            text.mid(static_cast<qsizetype>(begin), static_cast<qsizetype>(end - begin)) + wordJoiner;
        if (previous < count && shaped.details[previous].style == details.style && part == previousText) {
            details.firstGlyph = shaped.details[previous].firstGlyph; // in a long row of spaces
            details.glyphCount = shaped.details[previous].glyphCount;
            widths[cluster] = widths[previous];
            continue;
        }
        QTextLayout single(part, toFont(shaped.styles[details.style].font));
        single.setTextOption(option);
        single.beginLayout();
        QTextLine line = single.createLine();
        line.setNumColumns(static_cast<int>(part.size()));
        bool cut = false;
        details.firstGlyph = static_cast<std::uint32_t>(shaped.glyphs.size());
        widths[cluster] = read(line, offset - begin, shaped.end(cluster) - begin,
                               shaped.styles[details.style].font, 0, cut);
        dropEmptyGlyphs(cluster);
        details.glyphCount = static_cast<std::uint32_t>(shaped.glyphs.size()) - details.firstGlyph;
        single.endLayout();
        previous = cluster;
        previousText = part;
    }

    for (std::size_t first = 0; first < count;) {
        const ClusterDetails& details = shaped.details[first];
        const Style& style = shaped.styles[details.style];
        const std::size_t end = shaped.ligatureEnd(first);
        // Invisible characters, such as a soft hyphen, get no share of a ligature.
        const auto visible = [&](std::size_t k) {
            return end - first == 1 ||
                   QChar::category(shaped.text[shaped.clusters[k].begin]) != QChar::Other_Format;
        };
        Emu parts = 0, part = 0;
        for (std::size_t k = first; k < end; ++k)
            parts += visible(k) ? 1 : 0;
        const Emu width = scaled(widths[first], acrossOf(style.font));
        const Emu spacing = details.glyphCount > 0 ? style.letterSpacing : 0;
        for (std::size_t k = first; k < end; ++k) {
            if (!visible(k))
                continue;
            const Emu share = width * (part + 1) / parts - width * part / parts;
            shaped.clusters[k].advance = std::max<Emu>(0, share + spacing);
            ++part;
        }
        if (shaped.runs[details.run].rightToLeft) // the space behind is on the left
            for (std::size_t g = details.firstGlyph; g < details.firstGlyph + details.glyphCount; ++g)
                shaped.glyphs[g].offset.x += spacing * parts;
        first = end;
    }
}

} // namespace de::shaping
