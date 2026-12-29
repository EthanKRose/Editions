#include "platform/qt_text_shaper.h"

#include "core/text/graphemes.h"
#include "core/text/symbol_fonts.h"
#include "platform/qt_text_shaper_parts.h"

#include <QByteArray>
#include <QFontDatabase>
#include <QGlyphRun>
#include <QList>
#include <QTextBoundaryFinder>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <cmath>

// How it works. Qt shapes each paragraph once, at one large size, and shape() copies all of it into plain
// numbers. line() only selects from them, so no line is shaped twice and no Qt object leaves this file.
//
// - All text is shaped at 1000 pixels and scaled down. Qt rounds to 1/64 pixel, and the font systems of
//   macOS, Windows and Linux each round in their own way; at this size the rounding disappears.
// - Glyphs and widths come from QTextLine::glyphRuns for one cluster at a time. Its cost grows with the
// length
//   of the line, so the text is measured in short lines. Qt does not shape again at a line end. Simple
//   left-to-right text in one font is read a line at a time with QGlyphRun::stringIndexes, which is wrong in
//   fallback fonts.
// - Whether one cluster stands left of another depends only on the text between the two (the lowest
//   embedding level there), never on where the line ends. So the visual order of the whole paragraph, asked
//   once, gives the order of every line.
//
// shortcut: StyledSpan::language is ignored, because Qt shapes with the language of the default QLocale only,
// which useSameShapingEverywhere() fixes. Letter forms that depend on the language need a HarfBuzz shaper
// behind the same interface.
namespace de {

namespace shaping {

namespace {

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

QString toQString(std::u16string_view text) {
    return QString::fromUtf16(text.data(), static_cast<qsizetype>(text.size()));
}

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

} // namespace

std::uint32_t headChecksum(const QRawFont& font) {
    std::uint32_t result = 2166136261U; // FNV-1a
    const QByteArray head = font.fontTable("head");
    for (const char byte : head)
        result = (result ^ static_cast<unsigned char>(byte)) * 16777619U;
    return result;
}

Emu scaled(double pixels, Emu size) {
    return static_cast<Emu>(
        std::llround(std::clamp(pixels, -maxPixels, maxPixels) * static_cast<double>(size) / shapingPixels));
}

FontMetrics scaled(const LoadedFace& face, Emu size) {
    return {scaled(face.ascent, size), scaled(face.descent, size), scaled(face.leading, size)};
}

QFont toFont(const FontRequest& request, bool ligatures) {
    QFont font;
    if (!request.family.empty())
        font.setFamilies({toQString(request.family)}); // the constructor would split the name at commas
    font.setPixelSize(shapingPixels);
    font.setWeight(static_cast<QFont::Weight>(std::clamp(request.weight, 1, 1000)));
    font.setItalic(request.italic);
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setKerning(request.kerning);
    if (!ligatures) {
        font.setFeature("liga", 0);
        font.setFeature("clig", 0);
    }
    return font;
}

bool isSilent(char16_t c) {
    return c < 0x20 || (c >= 0x7F && c < 0xA0) || c == u'\u2028' || c == u'\u2029' || c == u'\uFFFC';
}

bool isSpace(char16_t c) { return isSilent(c) || QChar(c).isSpace(); }

std::size_t QtTextShaper::load(const QRawFont& font) {
    for (std::size_t i = loaded_.size(); i > 0; --i)
        if (loaded_[i - 1].font == font)
            return i - 1;
    const QString family = familyInFile(font);
    LoadedFace face{font, (QFontDatabase::hasFamily(family) ? family : font.familyName()).toStdU16String(),
                    font.styleName().toStdU16String()};
    face.headChecksum = headChecksum(font);
    // Damaged fonts say anything, and FreeType gives fonts of bitmaps a multiple of the truth. The tallest
    // real ones, for Nastaliq and Zapfino, stay below 4 times their size.
    const auto sane = [](double height, double usual) {
        return height >= 0 && height <= 4 * shapingPixels ? height : usual * shapingPixels;
    };
    face.ascent = sane(font.ascent(), 1);
    face.descent = sane(font.descent(), 0.25);
    face.leading = sane(font.leading(), 0);
    loaded_.push_back(std::move(face));
    return loaded_.size() - 1;
}

const QRawFont* QtTextShaper::find(const FontId& id) const {
    const QRawFont* result = nullptr;
    for (const LoadedFace& face : loaded_) {
        if (face.family != id.family || face.style != id.style || face.headChecksum != id.headChecksum)
            continue;
        const bool isAsked =
            face.font.weight() == id.weight && (face.font.style() != QFont::StyleNormal) == id.italic;
        if (!result || isAsked) // the system may imitate the weight that was asked for
            result = &face.font;
    }
    return result;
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
    showSymbols(*shaped, plain);
    addDirections(*shaped, plain);
    measure(*shaped, plain);
    return shaped;
}

// Puts the Unicode character in place of a code of a symbol font that is missing or lacks the code, as Symbol
// on macOS does. Each takes one code unit, so no offset changes.
void QtTextShaper::showSymbols(const ShapedParagraph& shaped, QString& text) {
    std::size_t style = shaped.styles.size(); // the one that `font` is of
    const QRawFont* font = nullptr;           // null if the system does not have the font
    for (std::size_t i = 0; i < shaped.clusters.size(); ++i) {
        QChar& c = text[static_cast<qsizetype>(shaped.clusters[i].begin)];
        const FontRequest& request = shaped.styles[shaped.details[i].style].font;
        const char16_t shown = shownFor(request.family, c.unicode());
        if (shown == c.unicode())
            continue;
        if (style != shaped.details[i].style) {
            style = shaped.details[i].style;
            font = QFontDatabase::hasFamily(toQString(request.family))
                       ? &loaded_[load(QRawFont::fromFont(toFont(request)))].font
                       : nullptr;
        }
        if (!font || !font->supportsCharacter(c))
            c = shown;
    }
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
    const std::u16string_view text = shaped.text;
    // From a boundary on: with the text before it, a long row of flags would take quadratic time.
    for (std::size_t at = 0; at < text.size(); at += nextGrapheme(text.substr(at), 0)) {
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
                                                ? LineBreak::Mandatory
                                                : LineBreak::Allowed;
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

} // namespace shaping

std::unique_ptr<TextShaper> makeQtTextShaper(Measuring measuring) {
    return std::make_unique<shaping::QtTextShaper>(measuring);
}

} // namespace de
