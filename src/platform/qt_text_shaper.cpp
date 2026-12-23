#include "platform/qt_text_shaper.h"

#include "core/text/graphemes.h"

#include <QByteArray>
#include <QFont>
#include <QFontDatabase>
#include <QGlyphRun>
#include <QList>
#include <QPointF>
#include <QRawFont>
#include <QString>
#include <QTextBoundaryFinder>
#include <QTextCharFormat>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <tuple>
#include <utility>

// How it works. Qt shapes each paragraph once, at one large size, and shape() copies all of it into plain
// numbers. line() only selects from them, so no line is shaped twice and no Qt object leaves this file.
//
// - All text is shaped at 1000 pixels and scaled down. Qt rounds to 1/64 pixel, and the font systems of
// macOS,
//   Windows and Linux each round in their own way; at this size the rounding disappears.
// - Glyphs, widths and directions come from QTextLine::glyphRuns for one cluster at a time. Its cost grows
// with
//   the length of the line, so the text is measured in short lines. Qt does not shape again at a line end.
//   QGlyphRun::stringIndexes is not used for them: it is wrong in fallback fonts.
// - Whether one cluster stands left of another depends only on the text between the two (the lowest
//   embedding level there), never on where the line ends. So the visual order of the whole paragraph, asked
//   once, gives the order of every line.
//
// shortcut: StyledSpan::language is ignored, because Qt shapes with the language of the default QLocale only.
// Letter forms that depend on the language need a HarfBuzz shaper behind the same interface.
namespace de {

namespace {

constexpr int shapingPixels = 1000;
constexpr int clustersPerLine = 64;
constexpr std::size_t maxFaces = 256;
constexpr Emu minSize = fromPoints(0.5), maxSize = fromPoints(1638); // the largest size of Word
constexpr Emu maxSpacing = fromPoints(1584);                         // its widest page
constexpr double maxPixels = 1e7;
constexpr char16_t softHyphen = u'\u00AD', wordJoiner = u'\u2060';

struct Glyph {
    std::uint32_t id = 0, face = 0; // index into ShapedParagraph::faces
    Point offset;                   // from the left end of its ligature or cluster
};

// What a Cluster does not tell. Glyphs and natural are those of the whole ligature, kept at its first
// cluster.
struct ClusterDetails {
    std::uint32_t firstGlyph = 0, glyphCount = 0;
    std::uint32_t ligature = 0; // the index of its first cluster; the own index outside of ligatures
    std::uint32_t style = 0, run = 0;
    bool space = false; // moves to the end of the paragraph's direction at the end of a line
};

struct Face {
    FontId id;
    FontMetrics metrics;
};

struct Style {
    FontRequest font;
    Emu letterSpacing = 0;
    FontMetrics metrics;
};

// Clusters of one direction that are next to each other on every line that holds them.
struct DirectionRun {
    std::size_t begin = 0; // text offset
    std::size_t visual = 0;
    bool rightToLeft = false;
};

struct ShapedParagraph final : ShapedText {
    std::u16string text;
    Direction base = Direction::LeftToRight;
    std::vector<Style> styles;
    std::vector<Face> faces;
    std::vector<DirectionRun> runs;
    std::vector<Cluster> clusters;
    std::vector<ClusterDetails> details;
    std::vector<Glyph> glyphs;

    std::size_t end(std::size_t cluster) const {
        return cluster + 1 < clusters.size() ? clusters[cluster + 1].begin : text.size();
    }
    std::size_t ligatureEnd(std::size_t cluster) const {
        const std::uint32_t first = details[cluster].ligature;
        do
            ++cluster;
        while (cluster < clusters.size() && details[cluster].ligature == first);
        return cluster;
    }
};

// A face as Qt gives it, measured in thousandths of the font size.
struct LoadedFace {
    QRawFont font;
    std::u16string family, style;
    std::uint32_t headChecksum = 0;
    double ascent = 0, descent = 0, leading = 0;
};

// The family name that the font file itself gives in English, or an empty one. Qt names a face as it was
// asked for on Linux and Windows, so one face could get several IDs.
QString familyInFile(const QRawFont& font) {
    const QByteArray table = font.fontTable("name");
    const auto number = [&](qsizetype at) {
        return at + 2 > table.size()
                   ? 0
                   : static_cast<unsigned char>(table[at]) * 256 + static_cast<unsigned char>(table[at + 1]);
    };
    constexpr int windows = 3, english = 0x409, family = 1, typographicFamily = 16;
    QString result;
    for (qsizetype i = 0; i < number(2); ++i) {
        const qsizetype record = 6 + 12 * i;
        const int name = number(record + 6);
        if (number(record) != windows || number(record + 4) != english ||
            (name != typographicFamily && (name != family || !result.isEmpty())))
            continue;
        const qsizetype start = number(4) + number(record + 10), length = number(record + 8);
        if (start + length > table.size())
            continue;
        result.clear();
        for (qsizetype at = start; at + 2 <= start + length; at += 2)
            result += QChar(static_cast<char16_t>(number(at)));
    }
    return result;
}

Emu scaled(double pixels, Emu size) {
    return static_cast<Emu>(
        std::llround(std::clamp(pixels, -maxPixels, maxPixels) * static_cast<double>(size) / shapingPixels));
}

FontMetrics scaled(const LoadedFace& face, Emu size) {
    return {scaled(face.ascent, size), scaled(face.descent, size), scaled(face.leading, size)};
}

QString toQString(std::u16string_view text) {
    return QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size()));
}

QFont toFont(const FontRequest& request, bool ligatures = true) {
    QFont font;
    if (!request.family.empty())
        font.setFamilies({toQString(request.family)}); // the constructor would split the name at commas
    font.setPixelSize(shapingPixels);
    font.setWeight(static_cast<QFont::Weight>(std::clamp(request.weight, 1, 1000)));
    font.setItalic(request.italic);
    font.setHintingPreference(QFont::PreferNoHinting);
    if (!ligatures) {
        font.setFeature("liga", 0);
        font.setFeature("clig", 0);
    }
    return font;
}

// Text without a glyph of its own: tabs, line breaks, controls and objects.
bool isSilent(char16_t c) {
    return c < 0x20 || (c >= 0x7F && c < 0xA0) || c == u'\u2028' || c == u'\u2029' || c == u'\uFFFC';
}

bool isMark(char16_t c) {
    const QChar::Category category = QChar::category(c);
    return category == QChar::Mark_NonSpacing || category == QChar::Mark_SpacingCombining ||
           category == QChar::Mark_Enclosing;
}

// Letters, marks and punctuation of European scripts. None of them is invisible, unlike joiners and the
// like.
bool alwaysHasGlyph(char16_t c) {
    return (c >= 0x20 && c < 0x590 && c != u'\u034F' && c != softHyphen) || (c >= 0x2010 && c < 0x2028);
}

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

bool isSpace(char16_t c) { return isSilent(c) || QChar(c).isSpace(); }

bool hasRightToLeft(const QString& text) {
    const QList<uint> codePoints = text.toUcs4();
    for (const uint c : codePoints) {
        switch (QChar::direction(c)) {
        case QChar::DirR:
        case QChar::DirAL:
        case QChar::DirAN:
        case QChar::DirRLE:
        case QChar::DirRLO:
        case QChar::DirRLI:
            return true;
        default:
            break;
        }
    }
    return false;
}

class QtTextShaper final : public TextShaper {
public:
    explicit QtTextShaper(Measuring measuring) : measuring_(measuring) {}

    Ref<ShapedText> shape(std::u16string_view text, std::span<const StyledSpan> spans,
                          Direction base) override {
        return shapeParagraph(text, spans, base);
    }

    std::span<const Cluster> clusters(const ShapedText& text) const override {
        return static_cast<const ShapedParagraph&>(text).clusters;
    }

    LineGlyphs line(const ShapedText& text, std::uint32_t begin, std::uint32_t end) override;

    FontMetrics metrics(const FontRequest& font) override {
        return scaled(loaded_[load(QRawFont::fromFont(toFont(font)))],
                      std::clamp(font.size, minSize, maxSize));
    }

private:
    std::shared_ptr<const ShapedParagraph> shapeParagraph(std::u16string_view text,
                                                          std::span<const StyledSpan> spans, Direction base);
    std::size_t load(const QRawFont& font);
    void addClusters(ShapedParagraph& shaped, std::span<const StyledSpan> spans);
    static void addBreaks(ShapedParagraph& shaped);
    void addDirections(ShapedParagraph& shaped, const QString& text);
    void measure(ShapedParagraph& shaped, const QString& text);

    Measuring measuring_;
    std::vector<LoadedFace> loaded_;
    QRawFont orderFont_; // any font; kept because making one takes a millisecond
};

std::size_t QtTextShaper::load(const QRawFont& font) {
    for (std::size_t i = loaded_.size(); i > 0; --i)
        if (loaded_[i - 1].font == font)
            return i - 1;
    const QString family = familyInFile(font);
    LoadedFace face{font, (QFontDatabase::hasFamily(family) ? family : font.familyName()).toStdU16String(),
                    font.styleName().toStdU16String()};
    face.headChecksum = 2166136261U; // FNV-1a
    const QByteArray head = font.fontTable("head");
    for (const char byte : head)
        face.headChecksum = (face.headChecksum ^ static_cast<unsigned char>(byte)) * 16777619U;
    face.ascent = font.ascent();
    face.descent = font.descent();
    face.leading = font.leading();
    loaded_.push_back(std::move(face));
    return loaded_.size() - 1;
}

std::shared_ptr<const ShapedParagraph>
QtTextShaper::shapeParagraph(std::u16string_view text, std::span<const StyledSpan> spans, Direction base) {
    if (loaded_.size() > maxFaces)
        loaded_.clear();
    auto shaped = std::make_shared<ShapedParagraph>();
    shaped->text = text;
    shaped->base = base;
    addClusters(*shaped, spans);
    addBreaks(*shaped);

    // Qt gets spaces in place of silent text. It would show a soft hyphen at the end of each measured
    // line.
    QString plain = toQString(text);
    for (QChar& c : plain) {
        if (isSilent(c.unicode()))
            c = u' ';
        else if (c == softHyphen)
            c = wordJoiner;
    }
    addDirections(*shaped, plain);
    measure(*shaped, plain);
    return shaped;
}

// The clusters without widths, and the styles. A cluster has the style at its first code unit.
void QtTextShaper::addClusters(ShapedParagraph& shaped, std::span<const StyledSpan> spans) {
    const auto addStyle = [&](const FontRequest& font, Emu spacing) {
        FontRequest request = font;
        request.size = std::clamp(font.size, minSize, maxSize);
        const Emu letterSpacing = std::clamp(spacing, -maxSpacing, maxSpacing);
        if (!shaped.styles.empty() && shaped.styles.back().font == request &&
            shaped.styles.back().letterSpacing == letterSpacing)
            return; // goes on: kerning and ligatures reach over the end of a span
        const FontMetrics measures = metrics(request);
        shaped.styles.push_back({std::move(request), letterSpacing, measures});
    };
    std::size_t next = 0; // the next span to use
    std::size_t covered = 0;
    for (std::size_t at = 0; at < shaped.text.size(); at = nextGrapheme(shaped.text, at)) {
        while (next < spans.size() && (shaped.styles.empty() || spans[next].begin <= at)) {
            const StyledSpan& span = spans[next];
            if (span.begin < span.end && span.end > covered && span.end > at) {
                if (span.begin < covered && at < covered)
                    break; // the earlier span still counts here
                addStyle(span.font, span.letterSpacing);
                covered = span.end;
            }
            ++next;
        }
        if (shaped.styles.empty())
            addStyle({{}, fromPoints(12)}, 0);
        const auto index = static_cast<std::uint32_t>(shaped.clusters.size());
        shaped.clusters.push_back({static_cast<std::uint32_t>(at)});
        ClusterDetails details;
        details.ligature = index;
        details.style = static_cast<std::uint32_t>(shaped.styles.size() - 1);
        details.space = isSpace(shaped.text[at]);
        shaped.details.push_back(details);
    }
}

void QtTextShaper::addBreaks(ShapedParagraph& shaped) {
    QTextBoundaryFinder finder(QTextBoundaryFinder::Line, toQString(shaped.text) + u'x');
    for (std::size_t i = 0; i < shaped.clusters.size(); ++i) {
        const auto end = static_cast<qsizetype>(shaped.end(i));
        while (finder.position() != -1 && finder.position() < end)
            finder.toNextBoundary();
        if (finder.position() == end)
            shaped.clusters[i].breakAfter = finder.boundaryReasons() & QTextBoundaryFinder::MandatoryBreak
                                                ? BreakKind::Mandatory
                                                : BreakKind::Allowed;
    }
}

// Finds the runs of one direction and their visual order. With a single raw font, Qt gives one glyph run
// for each of them, from left to right, and the first string index of each is right.
void QtTextShaper::addDirections(ShapedParagraph& shaped, const QString& text) {
    const bool baseRight = shaped.base == Direction::RightToLeft;
    std::vector<DirectionRun>& runs = shaped.runs;
    if (baseRight || hasRightToLeft(text)) {
        QTextLayout layout(text);
        if (!orderFont_.isValid() && !shaped.styles.empty()) {
            orderFont_ = QRawFont::fromFont(toFont(shaped.styles.front().font));
            orderFont_.setPixelSize(1); // Qt's coordinates end at 2^25 pixels
        }
        layout.setRawFont(orderFont_);
        QTextOption option;
        option.setTextDirection(baseRight ? Qt::RightToLeft : Qt::LeftToRight);
        option.setWrapMode(QTextOption::NoWrap);
        layout.setTextOption(option);
        layout.beginLayout();
        QTextLine line = layout.createLine();
        if (line.isValid()) {
            line.setLineWidth(maxPixels);
            for (const QGlyphRun& run : line.glyphRuns(-1, -1, QTextLayout::RetrieveStringIndexes))
                runs.push_back({static_cast<std::size_t>(run.stringIndexes().constFirst()), runs.size(),
                                run.isRightToLeft()});
        }
        layout.endLayout();
        std::sort(runs.begin(), runs.end(),
                  [](const DirectionRun& a, const DirectionRun& b) { return a.begin < b.begin; });
    }
    if (runs.empty())
        runs.push_back({0, 0, baseRight});
    std::size_t run = 0; // text without glyphs, such as direction marks, goes with the run before it
    for (std::size_t i = 0; i < shaped.clusters.size(); ++i) {
        while (run + 1 < runs.size() && runs[run + 1].begin <= shaped.clusters[i].begin)
            ++run;
        shaped.details[i].run = static_cast<std::uint32_t>(run);
    }
}

// Reads the glyphs and widths of all clusters from Qt.
void QtTextShaper::measure(ShapedParagraph& shaped, const QString& text) {
    const std::size_t count = shaped.clusters.size();
    if (count == 0)
        return;
    std::vector<double> widths(count, 0.0); // in pixels, of a whole ligature at its first cluster
    std::map<std::tuple<std::size_t, Emu, int, bool>, std::uint32_t> faces; // by loaded face and request
    const auto faceFor = [&](std::size_t loaded, const FontRequest& font) {
        const auto [face, added] = faces.try_emplace({loaded, font.size, font.weight, font.italic},
                                                     static_cast<std::uint32_t>(shaped.faces.size()));
        if (added)
            shaped.faces.push_back({{loaded_[loaded].family, loaded_[loaded].style, font.size,
                                     loaded_[loaded].headChecksum, font.weight, font.italic},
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
    option.setUseDesignMetrics(true);
    option.setWrapMode(QTextOption::WrapAnywhere);
    layout.setTextOption(option);

    // The width of a part of the text in pixels. Appends its glyphs.
    const auto read = [&](const QTextLine& line, std::size_t from, std::size_t to, const FontRequest& request,
                          double pen, bool& cut) {
        cut = false;
        const Emu size = request.size;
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
                     {scaled(positions[i].x(), size), scaled(positions[i].y() - line.ascent(), size)}});
        }
        for (std::size_t i = firstGlyph; i < shaped.glyphs.size(); ++i)
            shaped.glyphs[i].offset.x += scaled(pen, size) - scaled(left, size);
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
            if (shaped.details[last].style != shaped.details[first].style)
                return false;
            const auto clusterEnd = static_cast<qsizetype>(shaped.end(last));
            if (glyph == ids.size() || indexes[glyph] >= clusterEnd) {
                // Letters are a ligature with those before them. A mark behind a tab or a space with a mark
                // can look the same here, but they are none.
                if (parts.empty() || isSilent(shaped.text[shaped.clusters[parts.back().cluster].begin]) ||
                    shaped.end(last) - shaped.clusters[last].begin > 1 ||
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
                                         {scaled(positions[g].x(), font.size) - scaled(part.left, font.size),
                                          scaled(positions[g].y() - line.ascent(), font.size)}});
            details.glyphCount = static_cast<std::uint32_t>(shaped.glyphs.size()) - details.firstGlyph;
            widths[part.cluster] = parts[k + 1].left - part.left;
        }
        return true;
    };

    std::vector<std::size_t> lineEndSpaces;
    std::size_t i = 0;
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid() && i < count; line = layout.createLine()) {
        line.setNumColumns(clustersPerLine);
        std::size_t from = static_cast<std::size_t>(line.textStart());
        const std::size_t lineEnd = from + static_cast<std::size_t>(line.textLength());
        std::size_t spaces = lineEnd; // Qt gives no glyphs for spaces at the end of a line
        while (spaces > from && isSpace(shaped.text[spaces - 1]))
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
            if (from >= spaces && !isSilent(shaped.text[from])) {
                if (from == shaped.clusters[i].begin)
                    lineEndSpaces.push_back(i);
            } else if (!isSilent(shaped.text[from])) {
                bool cut = false;
                double width = read(line, from, to, font, widths[i], cut);
                // Qt joins a mark with the space that stands for a tab before it: always cut, whatever
                // follows.
                const bool joinedBefore =
                    from > 0 && isSilent(shaped.text[from - 1]) && isMark(shaped.text[from]);
                while (cut && !joinedBefore && next < count && shaped.end(next - 1) == to && to < lineEnd) {
                    to = std::min(shaped.end(next), lineEnd);
                    shaped.details[next].ligature = static_cast<std::uint32_t>(i);
                    ++next;
                    shaped.glyphs.resize(details.firstGlyph);
                    width = read(line, from, to, font, widths[i], cut);
                }
                widths[i] = std::clamp(widths[i] + width, 0.0, maxPixels);
                // Some systems give direction marks and joiners an empty glyph, others none.
                if (widths[i] == 0 && QChar::category(shaped.text[from]) == QChar::Other_Format)
                    shaped.glyphs.resize(details.firstGlyph);
            }
            details.glyphCount = static_cast<std::uint32_t>(shaped.glyphs.size()) - details.firstGlyph;
            from = to;
            if (shaped.end(next - 1) > to)
                break; // the rest is on the next line
            i = next;
        }
    }
    layout.endLayout();

    // They are measured apart, together with the clusters on both sides, which may be kerned with them.
    std::size_t previous = count;
    QString previousText;
    for (const std::size_t space : lineEndSpaces) {
        ClusterDetails& details = shaped.details[space];
        const auto neighbour = [&](std::size_t k) {
            return k < count && shaped.details[k].style == details.style &&
                   shaped.end(k) - shaped.clusters[k].begin <= 8; // long clusters would cost too much
        };
        const std::size_t offset = shaped.clusters[space].begin;
        const std::size_t begin =
            space > 0 && neighbour(space - 1) ? shaped.clusters[space - 1].begin : offset;
        const std::size_t end = shaped.end(neighbour(space + 1) ? space + 1 : space);
        const QString part =
            text.mid(static_cast<qsizetype>(begin), static_cast<qsizetype>(end - begin)) + wordJoiner;
        if (previous < count && shaped.details[previous].style == details.style && part == previousText) {
            details.firstGlyph = shaped.details[previous].firstGlyph; // in a long row of spaces
            details.glyphCount = shaped.details[previous].glyphCount;
            widths[space] = widths[previous];
            continue;
        }
        QTextLayout single(part, toFont(shaped.styles[details.style].font));
        single.setTextOption(option);
        single.beginLayout();
        QTextLine line = single.createLine();
        line.setNumColumns(static_cast<int>(part.size()));
        bool cut = false;
        details.firstGlyph = static_cast<std::uint32_t>(shaped.glyphs.size());
        widths[space] =
            read(line, offset - begin, offset - begin + 1, shaped.styles[details.style].font, 0, cut);
        details.glyphCount = static_cast<std::uint32_t>(shaped.glyphs.size()) - details.firstGlyph;
        single.endLayout();
        previous = space;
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
        const Emu width = scaled(widths[first], style.font.size);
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
        result.width += cluster.advance;
    }
    return result;
}

} // namespace

std::unique_ptr<TextShaper> makeQtTextShaper(Measuring measuring) {
    return std::make_unique<QtTextShaper>(measuring);
}

} // namespace de
