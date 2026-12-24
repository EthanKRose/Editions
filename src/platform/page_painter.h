#pragma once

#include "layout/layout_state.h"

#include <QColor>

#include <memory>
#include <optional>

class QPainter;

namespace de {

class ImageSource;

// The variable of the environment with the size in device pixels up to which Qt draws letters from images
// that it keeps. Larger ones are outlines, which take 100 times as long. Without it that is 64, which 12
// points reach at 200% on a Retina screen. Qt reads it once, so set it before the first text is drawn. Only
// for CoreText: FreeType draws nothing above 64 then. Qt does not document it.
inline constexpr const char* largestGlyphImage = "QT_MAX_CACHED_GLYPH_SIZE";

struct PaintOptions {
    std::optional<Rect> area = {}; // of the page: draw only the lines that can show in it, and clip to it
    ImageSource* images = nullptr; // for the pictures; without one they are grey boxes
};

// How a highlight is painted; not valid for none.
QColor highlightColor(Highlight highlight);

// Where the pictures of two versions of a page can differ, as wide as the page: the paragraphs that changed
// or moved, with room for what reaches out of their lines. Empty if they show the same. The pages are equally
// large.
std::optional<Rect> changedArea(const PageLayout& before, const PageLayout& after);

// Draws the content of pages on any QPainter: borders and shading of paragraphs, text, lines and marks on it,
// labels, tab leaders, bar tabs, pictures, and grey boxes for opaque content and for pictures that are not
// there yet or cannot be shown. The paper, the caret and the
// selection are up to the caller.
//
// The painter's unit is one point, from the top left corner of the page, so the caller sets the zoom with
// QPainter::scale(). Positions come from the layout and glyphs have no hinting, so zoom only changes the
// size.
//
// A font is made here from its FontId. If that gives another face than the layout had, the text is shaped
// again with the fonts of this thread.
//
// Create, use and destroy it on one thread, with a QGuiApplication. It remembers fonts and the colors of
// authors, so keep it as long as the document is shown.
class PagePainter {
public:
    PagePainter();
    ~PagePainter();
    PagePainter(const PagePainter&) = delete;
    PagePainter(PagePainter&&) = delete;
    PagePainter& operator=(const PagePainter&) = delete;
    PagePainter& operator=(PagePainter&&) = delete;

    void paint(QPainter& painter, const PageLayout& page, const PaintOptions& options = {});

private:
    class Drawing;
    struct Known;
    std::unique_ptr<Known> known_;
};

} // namespace de
