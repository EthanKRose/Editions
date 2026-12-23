#pragma once

#include "platform/page_painter.h"
#include "platform/qt_text_shaper_parts.h"

#include <QColor>
#include <QRawFont>

#include <memory>
#include <string>
#include <vector>

namespace de {

// What a PagePainter remembers from page to page: the fonts of its thread, and the colors of authors.
struct PagePainter::Known {
    struct Font {
        FontId id;
        QRawFont font;    // not valid: this thread does not have it
        double scale = 1; // to draw it with
        // An imitated bold that is missing in outlines: how far to the right they are drawn once more. In
        // the unit of the font.
        double boldShift = 0;
    };
    std::vector<Font> fonts;
    std::vector<std::u16string> authors;           // in the order of their colors
    std::unique_ptr<shaping::QtTextShaper> shaper; // for text in fonts that this thread does not have

    // Of this thread; not valid if it does not have the face.
    const Font& font(const FontId& id);
    // shortcut: more authors than colors share them; choose more colors with the list of changes in M6.
    QColor colorOf(const std::u16string& author);

private:
    static Font sized(const FontId& id, const QRawFont& made);
};

} // namespace de
