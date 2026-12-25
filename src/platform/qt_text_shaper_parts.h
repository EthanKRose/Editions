#pragma once

#include "layout/text_shaper.h"
#include "platform/qt_text_shaper.h"

#include <QFont>
#include <QRawFont>
#include <QString>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The parts that the files of QtTextShaper share. Everyone else uses qt_text_shaper.h.
namespace de::shaping {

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

// What a Cluster does not tell. The glyphs are those of the whole ligature, kept at its first cluster.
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

std::uint32_t headChecksum(const QRawFont& font); // see FontId
Emu scaled(double pixels, Emu size);
FontMetrics scaled(const LoadedFace& face, Emu size);
QFont toFont(const FontRequest& request, bool ligatures = true);

// Text without a glyph of its own: tabs, line breaks, controls and objects.
bool isSilent(char16_t c);
bool isSpace(char16_t c);

// See qt_text_shaper.cpp for how it works.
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

    // The font of a face in what this shaper made last, or null. Valid until the next call of another
    // function.
    const QRawFont* find(const FontId& id) const;

private:
    std::shared_ptr<const ShapedParagraph> shapeParagraph(std::u16string_view text,
                                                          std::span<const StyledSpan> spans, Direction base);
    std::size_t load(const QRawFont& font);
    void addClusters(ShapedParagraph& shaped, std::span<const StyledSpan> spans);
    void showSymbols(const ShapedParagraph& shaped, QString& text);
    static void addBreaks(ShapedParagraph& shaped);
    void addDirections(ShapedParagraph& shaped, const QString& text);
    void measure(ShapedParagraph& shaped, const QString& text);

    Measuring measuring_;
    std::vector<LoadedFace> loaded_;
    QRawFont orderFont_; // any font; kept because making one takes a millisecond
};

} // namespace de::shaping
