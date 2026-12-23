#include "platform/page_painter_known.h"

#include <QByteArray>
#include <QFont>
#include <QGlyphRun>
#include <QImage>
#include <QList>
#include <QPainter>
#include <QPainterPath>
#include <QPointF>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>

namespace de {

namespace {

// Of authors; all can be read on white.
constexpr QRgb authorColors[] = {0xFFB5082E, 0xFF2E5AAC, 0xFF1E7B34, 0xFF7B3FA0,
                                 0xFFA65300, 0xFF00737A, 0xFFB0197E, 0xFF5B5B00};

// CoreText imitates bold by drawing the image of a letter twice, half a line apart, but Qt's outlines of
// it are the regular ones. With FreeType they are bold.
double missingBold(const FontId& id, const QRawFont& made) {
    if (id.weight < QFont::DemiBold)
        return 0;
    QFont regular = shaping::toFont({id.family, id.size, QFont::Normal, id.italic, 100, false});
    regular.setPixelSize(static_cast<int>(made.pixelSize()));
    const QList<quint32> glyphs = made.glyphIndexesForString(QStringLiteral("n"));
    const bool isRegular = !glyphs.empty() && made.pathForGlyph(glyphs.front()) ==
                                                  QRawFont::fromFont(regular).pathForGlyph(glyphs.front());
    return isRegular ? made.lineThickness() / 2 : 0;
}

// Whether the face itself lacks the look that was asked for, by the style bits of its header.
bool isImitated(const FontId& id, const QRawFont& font) {
    const QByteArray head = font.fontTable("head");
    const unsigned bits = head.size() > 45 ? static_cast<unsigned char>(head.at(45)) : 0;
    return (id.italic && (bits & 2U) == 0) || (id.weight >= QFont::DemiBold && (bits & 1U) == 0);
}

bool drawsLarge(const QRawFont& font) {
    constexpr int size = 80; // in device pixels
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QGlyphRun run;
    run.setRawFont(font);
    run.setGlyphIndexes(font.glyphIndexesForString(QStringLiteral("n")));
    run.setPositions({QPointF()});
    QPainter painter(&image);
    painter.scale(size / font.pixelSize(), size / font.pixelSize());
    painter.drawGlyphRun(QPointF(0, font.pixelSize()), run);
    painter.end();
    const auto* pixels = image.constBits();
    return std::any_of(pixels, pixels + image.sizeInBytes(), [](uchar each) { return each != 0; });
}

} // namespace

// The font in the size of the id. The exact size is best, but with FreeType a QRawFont whose size was
// changed draws nothing from 64 device pixels on, where Qt takes outlines instead of images. Such a font
// keeps its size and is drawn with a scale. That is right for all fonts, but slow for large letters. The
// same goes for an italic or bold that the system imitates: CoreText loses it with a new size.
PagePainter::Known::Font PagePainter::Known::sized(const FontId& id, const QRawFont& made) {
    if (!made.isValid())
        return {id, made};
    QRawFont exact = made;
    exact.setPixelSize(toPoints(id.size));
    if (!isImitated(id, made) && drawsLarge(exact))
        return {id, exact};
    return {id, made, toPoints(id.size) / made.pixelSize(), missingBold(id, made)};
}

const PagePainter::Known::Font& PagePainter::Known::font(const FontId& id) {
    auto found = std::ranges::find(fonts, id, &Font::id);
    if (found == fonts.end()) {
        constexpr std::size_t most = 256;
        if (fonts.size() == most)
            fonts.clear();
        // Kerning does not matter for single glyphs, but Qt takes 15 ms to look a font up again with
        // another setting, and most text has none.
        QFont named = shaping::toFont({id.family, id.size, id.weight, id.italic, 100, false});
        named.setPixelSize(static_cast<int>(std::ceil(toPoints(id.size)))); // whole only
        const QRawFont made = QRawFont::fromFont(named);
        const bool isSame =
            shaping::headChecksum(made) == id.headChecksum && made.styleName().toStdU16String() == id.style;
        fonts.push_back(sized(id, isSame ? made : QRawFont()));
        found = std::prev(fonts.end());
    }
    if (!found->font.isValid() && shaper)
        if (const QRawFont* shaped = shaper->find(id))
            *found = sized(id, *shaped);
    return *found;
}

QColor PagePainter::Known::colorOf(const std::u16string& author) {
    auto found = std::ranges::find(authors, author);
    if (found == authors.end())
        found = authors.insert(authors.end(), author);
    return QColor::fromRgb(
        authorColors[static_cast<std::size_t>(found - authors.begin()) % std::size(authorColors)]);
}

} // namespace de
