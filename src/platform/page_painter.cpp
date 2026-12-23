#include "platform/page_painter.h"

#include "layout/run_font.h"
#include "platform/box_painter.h"
#include "platform/qt_text_shaper_parts.h"

#include <QByteArray>
#include <QColor>
#include <QFont>
#include <QGlyphRun>
#include <QImage>
#include <QLineF>
#include <QList>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRawFont>
#include <QRectF>
#include <QString>
#include <QTransform>
#include <QtEnvironmentVariables>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace de {

namespace {

constexpr QRgb boxFill = 0xFFE6E6E6, boxFrame = 0xFFA0A0A0, errorColor = 0xFFC00000;
// Of authors; all can be read on white.
constexpr QRgb authorColors[] = {0xFFB5082E, 0xFF2E5AAC, 0xFF1E7B34, 0xFF7B3FA0,
                                 0xFFA65300, 0xFF00737A, 0xFFB0197E, 0xFF5B5B00};

QColor colorOf(Highlight highlight) {
    switch (highlight) {
    case Highlight::None:
        return {};
    case Highlight::Black:
        return QColor(0, 0, 0);
    case Highlight::Blue:
        return QColor(0, 0, 255);
    case Highlight::Cyan:
        return QColor(0, 255, 255);
    case Highlight::Green:
        return QColor(0, 255, 0);
    case Highlight::Magenta:
        return QColor(255, 0, 255);
    case Highlight::Red:
        return QColor(255, 0, 0);
    case Highlight::Yellow:
        return QColor(255, 255, 0);
    case Highlight::White:
        return QColor(255, 255, 255);
    case Highlight::DarkBlue:
        return QColor(0, 0, 128);
    case Highlight::DarkCyan:
        return QColor(0, 128, 128);
    case Highlight::DarkGreen:
        return QColor(0, 128, 0);
    case Highlight::DarkMagenta:
        return QColor(128, 0, 128);
    case Highlight::DarkRed:
        return QColor(128, 0, 0);
    case Highlight::DarkYellow:
        return QColor(128, 128, 0);
    case Highlight::DarkGray:
        return QColor(128, 128, 128);
    case Highlight::LightGray:
        return QColor(192, 192, 192);
    }
    return {};
}

// The size in device pixels from which on Qt draws letters as outlines instead of images.
double outlinesFrom() {
    static const int size = qEnvironmentVariableIntValue(largestGlyphImage);
    return size > 0 ? size : 64;
}

bool isDark(const QColor& color) {
    constexpr int middle = 100;
    return color.isValid() && qGray(color.rgb()) < middle;
}

// The index of the span of a character. The content has text there, so it has a span.
std::size_t spanAt(const InlineContent& content, std::uint32_t offset) {
    const auto next = std::ranges::upper_bound(content.spans, offset, {}, &StyledSpan::begin);
    return static_cast<std::size_t>(std::distance(content.spans.begin(), next)) - 1;
}

Emu fullSizeOf(const InlineContent& content, std::size_t span) {
    return fullSize(content.spans[span].font.size, content.looks[span].isSmall);
}

// Text or an object on a line in one look, in points on the page.
struct Stretch {
    double left = 0, right = 0;
    const SpanLook* look = nullptr;
    double size = 0;      // of the font, without small capitals
    bool isSpace = false; // if that matters
    double strikeAt = 0;  // above the baseline
};

} // namespace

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
    const Font& font(const FontId& id) {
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
            const bool isSame = shaping::headChecksum(made) == id.headChecksum &&
                                made.styleName().toStdU16String() == id.style;
            fonts.push_back(sized(id, isSame ? made : QRawFont()));
            found = std::prev(fonts.end());
        }
        if (!found->font.isValid() && shaper)
            if (const QRawFont* shaped = shaper->find(id))
                *found = sized(id, *shaped);
        return *found;
    }

    // shortcut: more authors than colors share them; choose more colors with the list of changes in M6.
    QColor colorOf(const std::u16string& author) {
        auto found = std::ranges::find(authors, author);
        if (found == authors.end())
            found = authors.insert(authors.end(), author);
        return QColor::fromRgb(
            authorColors[static_cast<std::size_t>(found - authors.begin()) % std::size(authorColors)]);
    }

private:
    // The font in the size of the id. The exact size is best, but with FreeType a QRawFont whose size was
    // changed draws nothing from 64 device pixels on, where Qt takes outlines instead of images. Such a font
    // keeps its size and is drawn with a scale. That is right for all fonts, but slow for large letters. The
    // same goes for an italic or bold that the system imitates: CoreText loses it with a new size.
    static Font sized(const FontId& id, const QRawFont& made) {
        if (!made.isValid())
            return {id, made};
        QRawFont exact = made;
        exact.setPixelSize(toPoints(id.size));
        if (!isImitated(id, made) && drawsLarge(exact))
            return {id, exact};
        return {id, made, toPoints(id.size) / made.pixelSize(), missingBold(id, made)};
    }

    // CoreText imitates bold by drawing the image of a letter twice, half a line apart, but Qt's outlines of
    // it are the regular ones. With FreeType they are bold.
    static double missingBold(const FontId& id, const QRawFont& made) {
        if (id.weight < QFont::DemiBold)
            return 0;
        QFont regular = shaping::toFont({id.family, id.size, QFont::Normal, id.italic, 100, false});
        regular.setPixelSize(static_cast<int>(made.pixelSize()));
        const QList<quint32> glyphs = made.glyphIndexesForString(QStringLiteral("n"));
        const bool isRegular =
            !glyphs.empty() &&
            made.pathForGlyph(glyphs.front()) == QRawFont::fromFont(regular).pathForGlyph(glyphs.front());
        return isRegular ? made.lineThickness() / 2 : 0;
    }

    // Whether the face itself lacks the look that was asked for, by the style bits of its header.
    static bool isImitated(const FontId& id, const QRawFont& font) {
        const QByteArray head = font.fontTable("head");
        const unsigned bits = head.size() > 45 ? static_cast<unsigned char>(head.at(45)) : 0;
        return (id.italic && (bits & 2U) == 0) || (id.weight >= QFont::DemiBold && (bits & 1U) == 0);
    }

    static bool drawsLarge(const QRawFont& font) {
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
};

namespace {

// How far something can reach out of the line, up or down.
Emu reachOf(const Line& line) {
    Emu result = 0;
    for (const LinePart& part : line.parts) {
        Emu moved = 0;
        for (const GlyphSpan& span : part.glyphs.visual)
            for (const Point& position : span.positions)
                moved = std::max(moved, std::abs(position.y));
        result = std::max({result, part.height, part.glyphs.ascent + part.glyphs.descent + moved});
    }
    return result;
}

} // namespace

std::optional<Rect> changedArea(const PageLayout& before, const PageLayout& after) {
    const auto [oldFrom, newFrom] = std::ranges::mismatch(before.items, after.items);
    const auto [oldTo, newTo] =
        std::ranges::mismatch(std::ranges::subrange(oldFrom, before.items.end()) | std::views::reverse,
                              std::ranges::subrange(newFrom, after.items.end()) | std::views::reverse);
    Emu top = std::numeric_limits<Emu>::max(), bottom = std::numeric_limits<Emu>::min();
    const auto add = [&](const PlacedFragment& placed) {
        for (const PlacedLine& line : placed.fragment->lines) {
            const Emu reach = reachOf(*line.line), start = placed.origin.y + line.y;
            top = std::min(top, start - reach);
            bottom = std::max(bottom, start + line.line->height + reach);
        }
        if (const std::optional<ParagraphBox>& box = placed.fragment->box) {
            top = std::min(top, placed.origin.y + box->rect.y);
            bottom = std::max(bottom, placed.origin.y + box->rect.y + box->rect.height);
        }
    };
    std::for_each(oldFrom, oldTo.base(), add);
    std::for_each(newFrom, newTo.base(), add);
    if (top > bottom)
        return {};
    return Rect{0, top, after.width, bottom - top};
}

// One call of paint().
class PagePainter::Drawing {
public:
    Drawing(QPainter& painter, const PageLayout& page, const PaintOptions& options, Known& known)
        : painter_(painter), page_(page), options_(options), known_(known) {
        const double scale = std::sqrt(std::abs(painter.deviceTransform().determinant()));
        pixel_ = scale > 0 ? 1 / scale : 1;
    }

    // All that is behind text goes first: lines may overlap. Borders lie over the shading of neighbours.
    void run() {
        for (const bool isShading : {true, false})
            for (const PlacedFragment& placed : page_.items)
                drawParagraphBox(placed, isShading);
        for (const bool isBehind : {true, false})
            for (const PlacedFragment& placed : page_.items)
                for (const PlacedLine& line : placed.fragment->lines)
                    if (canShow(*line.line, placed.origin.y + line.y))
                        drawLine(placed, line, isBehind);
    }

private:
    void drawParagraphBox(const PlacedFragment& placed, bool isShading) {
        const std::optional<ParagraphBox>& box = placed.fragment->box;
        if (!box)
            return;
        const Rect& rect = box->rect;
        const Emu top = placed.origin.y + rect.y;
        const std::optional<Rect>& area = options_.area;
        if (area && (top >= area->y + area->height || top + rect.height <= area->y))
            return;
        const QRectF place(toPoints(placed.origin.x + rect.x), toPoints(top), toPoints(rect.width),
                           toPoints(rect.height));
        if (isShading)
            fillBox(painter_, place, colorOf(placed.fragment->props->shading.value_or(Shading())));
        else
            drawBorders(painter_, place, *box);
    }

    // ---- Lines ----

    bool canShow(const Line& line, Emu top) const {
        if (!options_.area)
            return true;
        const Emu over = reachOf(line);
        const Rect& area = *options_.area;
        return top - over < area.y + area.height && top + line.height + over > area.y;
    }

    void drawLine(const PlacedFragment& placed, const PlacedLine& at, bool isBehind) {
        fragment_ = placed.fragment.get();
        line_ = at.line.get();
        left_ = placed.origin.x;
        isRight_ = fragment_->props && fragment_->props->rightToLeft.value_or(false);
        if (fragment_->content)
            end_ = shownEnd(*line_, *fragment_->content, page_.body.rect.width, isRight_);
        const Emu top = placed.origin.y + at.y;
        top_ = toPoints(top);
        baseline_ = toPoints(top + line_->baseline);
        if (isBehind) {
            Emu ascent = 0, descent = 0;
            for (const LinePart& part : line_->parts) {
                ascent = std::max(ascent, part.glyphs.ascent);
                descent = std::max(descent, part.glyphs.descent);
            }
            textTop_ = ascent > 0 ? baseline_ - toPoints(ascent) : top_;
            textBottom_ = ascent > 0 ? baseline_ + toPoints(descent) : top_ + toPoints(line_->height);
        } else {
            drawBars();
        }
        for (const LinePart& part : line_->parts) {
            const std::vector<Stretch> stretches = stretchesOf(part);
            if (part.leader != TabLeader::None && !isBehind)
                drawLeader(part.leader, stretches.front());
            if (part.kind == LinePart::Kind::Label && part.leader != TabLeader::None)
                continue; // the tab behind a label has nothing else of its look
            if (isBehind) {
                for (const Stretch& each : stretches) {
                    const QColor marked = colorOf(each.look->props->highlight.value_or(Highlight::None));
                    fill(each.left, textTop_, each.right, textBottom_,
                         marked.isValid() ? marked : colorOf(each.look->props->shading.value_or(Shading())));
                }
                drawBox(part);
                continue;
            }
            drawGlyphs(part, stretches);
            for (const Stretch& each : stretches)
                drawMarks(each);
        }
    }

    // A bar tab stop is a line at its place through the paragraph, whether there is a tab or not.
    void drawBars() {
        if (!fragment_->props || !fragment_->props->tabs)
            return;
        const Rect& body = page_.body.rect;
        for (const TabStop& stop : *fragment_->props->tabs) {
            if (stop.kind != TabKind::Bar)
                continue;
            const Emu position = limited(stop.position, -maxLength);
            const double x = toPoints(isRight_ ? body.x + body.width - position : body.x + position);
            const double half = std::max(0.5, pixel_) / 2;
            fill(x - half, top_, x + half, top_ + toPoints(line_->height), Qt::black);
        }
    }

    // ---- Looks ----

    // The parts of a part that look the same, from left to right. None for the box of an opaque block.
    std::vector<Stretch> stretchesOf(const LinePart& part) {
        std::vector<Stretch> result;
        const double left = toPoints(left_ + part.x);
        if (part.kind == LinePart::Kind::Label) {
            labelLook_.props = fragment_->labelLook;
            result.push_back({left, left + toPoints(part.width), &labelLook_,
                              toPoints(labelText(part.shown, *labelLook_.props).font.size)});
        } else if (fragment_->content) {
            const InlineContent& content = *fragment_->content;
            const auto add = [&](std::uint32_t begin, double from, double to) {
                const std::size_t span = spanAt(content, begin);
                const Underline line = content.looks[span].props->underline.value_or(Underline());
                const bool isSpace = line.style == UnderlineStyle::Words && content.text[begin] == u' ';
                if (result.empty() || result.back().look != &content.looks[span] ||
                    result.back().isSpace != isSpace)
                    result.push_back(
                        {from, to, &content.looks[span], toPoints(fullSizeOf(content, span)), isSpace});
                result.back().right = to;
            };
            if (part.kind != LinePart::Kind::Text)
                add(part.begin, left, left + toPoints(part.width));
            const std::vector<PlacedCluster>& clusters = part.glyphs.clusters;
            const auto shown = [&](Emu x) { // spaces at the end hang over the edge of the region
                return toPoints(left_ + (isRight_ ? std::max(part.x + x, end_) : std::min(part.x + x, end_)));
            };
            for (std::size_t i = 0; i < clusters.size(); ++i)
                add(clusters[i].begin, shown(clusters[i].x),
                    shown(i + 1 < clusters.size() ? clusters[i + 1].x : part.glyphs.width));
        }
        for (Stretch& each : result)
            each.strikeAt =
                part.height > 0
                    ? toPoints(part.height) / 2
                    : toPoints(baselineShift(*each.look->props, fromPoints(each.size))) + each.size * 0.3;
        return result;
    }

    QColor authorColor(const std::optional<ChangeMark>& mark) {
        return mark ? known_.colorOf(mark->info->author) : QColor();
    }
    QColor textColor(const SpanLook& look) {
        if (look.marks && (look.marks->deleted || look.marks->inserted))
            return authorColor(look.marks->deleted ? look.marks->deleted : look.marks->inserted);
        if (look.missingTarget)
            return QColor::fromRgb(errorColor);
        const Color color = look.props->color.value_or(Color());
        if (!color.automatic)
            return QColor::fromRgb(color.rgb);
        const QColor marked = colorOf(look.props->highlight.value_or(Highlight::None));
        const QColor behind = marked.isValid() ? marked : colorOf(look.props->shading.value_or(Shading()));
        const QColor ground =
            fragment_->props ? colorOf(fragment_->props->shading.value_or(Shading())) : QColor();
        return isDark(behind.isValid() ? behind : ground) ? Qt::white : Qt::black;
    }

    // ---- Glyphs ----

    void drawGlyphs(const LinePart& part, const std::vector<Stretch>& stretches) {
        if (part.glyphs.visual.empty())
            return;
        QPointF origin(toPoints(left_ + part.x), baseline_);
        if (!fragment_->content) { // in the middle of the box
            origin.rx() += toPoints(part.width - part.glyphs.width) / 2;
            origin.ry() += toPoints(part.glyphs.ascent - part.glyphs.descent - part.height) / 2;
        }
        std::vector<GlyphSpan> again;
        if (!hasFonts(part))
            again = shapedAgain(part);
        const std::vector<GlyphSpan>& spans = again.empty() ? part.glyphs.visual : again;

        std::vector<QColor> colors;
        colors.reserve(stretches.size());
        for (const Stretch& each : stretches)
            colors.push_back(textColor(*each.look));
        const bool isPlain = part.kind != LinePart::Kind::Text ||
                             std::ranges::adjacent_find(colors, std::not_equal_to()) == colors.end();
        const std::vector<Shade> shades = isPlain ? std::vector<Shade>() : shadesOf(part);
        for (const GlyphSpan& span : spans) {
            if (isPlain)
                drawRun(span, 0, span.glyphs.size(), origin,
                        colors.empty() ? QColor(Qt::black) : colors.front());
            else
                drawColored(span, shades, origin);
        }
    }

    void drawRun(const GlyphSpan& span, std::size_t first, std::size_t last, QPointF origin,
                 const QColor& color) {
        if (first == last)
            return;
        const Known::Font& font = known_.font(span.font);
        // The scale across the letters is that of a stretched font too. The positions count it already.
        const double stretch = span.font.stretch / 100.0, across = font.scale * stretch;
        QList<quint32> glyphs;
        QList<QPointF> positions;
        for (std::size_t i = first; i < last; ++i) {
            glyphs.push_back(span.glyphs[i]);
            positions.push_back(
                {toPoints(span.positions[i].x) / across, toPoints(span.positions[i].y) / font.scale});
        }
        QGlyphRun run;
        run.setRawFont(font.font);
        run.setGlyphIndexes(glyphs);
        run.setPositions(positions);
        painter_.setPen(color);
        const QTransform before = painter_.transform();
        painter_.scale(across, font.scale);
        const QPointF place(origin.x() / across, origin.y() / font.scale);
        painter_.drawGlyphRun(place, run);
        // Qt goes by the area of a letter.
        if (font.boldShift > 0 &&
            font.font.pixelSize() * font.scale * std::sqrt(stretch) >= outlinesFrom() * pixel_)
            painter_.drawGlyphRun(place + QPointF(font.boldShift, 0), run);
        painter_.setTransform(before);
    }

    // A cluster of a part that has several colors, in points on the page.
    struct Shade {
        std::uint32_t begin = 0;
        double left = 0, right = 0;
        QColor color;
        bool hasGlyphs = false; // not if it is a later part of a ligature
    };

    std::vector<Shade> shadesOf(const LinePart& part) { // in the order of the text
        const InlineContent& content = *fragment_->content;
        const std::vector<PlacedCluster>& clusters = part.glyphs.clusters;
        std::vector<Shade> result;
        for (std::size_t i = 0; i < clusters.size(); ++i) {
            const Emu end = i + 1 < clusters.size() ? clusters[i + 1].x : part.glyphs.width;
            result.push_back({clusters[i].begin, toPoints(left_ + part.x + clusters[i].x),
                              toPoints(left_ + part.x + end),
                              textColor(content.looks[spanAt(content, clusters[i].begin)])});
        }
        std::ranges::sort(result, {}, &Shade::begin);
        for (const GlyphSpan& span : part.glyphs.visual)
            for (const std::uint32_t cluster : span.clusters)
                if (const auto at = std::ranges::lower_bound(result, cluster, {}, &Shade::begin);
                    at != result.end())
                    at->hasGlyphs = true;
        return result;
    }

    // A ligature with several colors is drawn once for each of them, clipped to the place of its clusters.
    void drawColored(const GlyphSpan& span, const std::vector<Shade>& shades, QPointF origin) {
        std::size_t first = 0; // glyphs from here on wait to be drawn in this color
        QColor color;
        for (std::size_t i = 0; i < span.glyphs.size(); ++i) {
            const auto from = std::ranges::lower_bound(shades, span.clusters[i], {}, &Shade::begin);
            if (from == shades.end())
                continue;
            const auto to = std::ranges::find_if(from + 1, shades.end(), &Shade::hasGlyphs);
            const bool isSplit = std::any_of(from, to, [&](const Shade& each) {
                return each.color != from->color && each.right > each.left;
            });
            if (isSplit || from->color != color) {
                drawRun(span, first, i, origin, color);
                first = i;
                color = from->color;
            }
            if (!isSplit)
                continue;
            double left = from->left, right = from->right;
            for (auto each = from; each != to; ++each) {
                left = std::min(left, each->left);
                right = std::max(right, each->right);
            }
            for (auto each = from; each != to; ++each) { // the ends may reach out of the ligature
                const double over = toPoints(span.font.size);
                const double start = each->left <= left ? left - over : each->left;
                const double end = each->right >= right ? right + over : each->right;
                if (each->right <= each->left)
                    continue;
                painter_.save();
                painter_.setClipRect(QRectF(start, 0, end - start, toPoints(page_.height)),
                                     Qt::IntersectClip);
                drawRun(span, i, i + 1, origin, each->color);
                painter_.restore();
            }
            first = i + 1;
        }
        drawRun(span, first, span.glyphs.size(), origin, color);
    }

    bool hasFonts(const LinePart& part) {
        return std::ranges::all_of(part.glyphs.visual, [this](const GlyphSpan& span) {
            return known_.font(span.font).font.isValid();
        });
    }

    // The glyphs of the part in fonts of this thread, each cluster at its old place. Empty if shaping brought
    // back the fonts that were missing.
    std::vector<GlyphSpan> shapedAgain(const LinePart& part) {
        const InlineContent* content = fragment_->content.get();
        const bool isText = part.kind == LinePart::Kind::Text;
        const FontId& font = part.glyphs.visual.front().font;
        std::u16string_view text = part.shown;
        LabelText label;
        std::vector<StyledSpan> spans{{0,
                                       static_cast<std::uint32_t>(text.size()),
                                       {font.family, font.size, font.weight, font.italic, font.stretch}}};
        if (isText) {
            // With the character behind it, so that a soft hyphen at the end of the line shows.
            text = std::u16string_view(content->text).substr(part.begin, part.end + 1 - part.begin);
            spans.clear();
            for (std::size_t i = spanAt(*content, part.begin);
                 i < content->spans.size() && content->spans[i].begin < part.end + 1; ++i) {
                spans.push_back(content->spans[i]);
                spans.back().begin = std::max(spans.back().begin, part.begin) - part.begin;
                spans.back().end -= part.begin;
            }
        } else if (part.kind == LinePart::Kind::Label) {
            label = labelText(part.shown, *fragment_->labelLook);
            text = label.text;
            spans = label.spans;
        } else if (content) {
            spans.front().font = content->spans[spanAt(*content, part.begin)].font;
        }

        if (!known_.shaper)
            known_.shaper = std::make_unique<shaping::QtTextShaper>(Measuring::Automatic);
        const Ref<ShapedText> shaped =
            known_.shaper->shape(text, spans, isRight_ ? Direction::RightToLeft : Direction::LeftToRight);
        LineGlyphs result = known_.shaper->line(
            *shaped, 0, isText ? part.end - part.begin : static_cast<std::uint32_t>(text.size()));
        if (hasFonts(part))
            return {};

        std::unordered_map<std::uint32_t, Emu> moved; // justified text has wider spaces
        for (const PlacedCluster& each : part.glyphs.clusters)
            moved[each.begin] += each.x;
        for (const PlacedCluster& each : result.clusters)
            moved[part.begin + each.begin] -= each.x;
        for (GlyphSpan& span : result.visual)
            for (std::size_t i = 0; i < span.glyphs.size(); ++i) {
                span.clusters[i] = isText ? part.begin + span.clusters[i] : part.begin;
                if (isText)
                    span.positions[i].x += moved[span.clusters[i]];
                if (part.kind == LinePart::Kind::Label) {
                    span.positions[i].y -= baselineShift(*fragment_->labelLook, label.font.size);
                } else if (content) {
                    const std::size_t at = spanAt(*content, span.clusters[i]);
                    span.positions[i].y -= baselineShift(*content->looks[at].props, fullSizeOf(*content, at));
                }
            }
        return std::move(result.visual);
    }

    // ---- Lines and boxes ----

    // Edges are whole pixels, so that neighbours meet and thin lines are sharp.
    void fill(double left, double top, double right, double bottom, const QColor& color) {
        if (color.isValid())
            painter_.fillRect(QRectF(left, top, right - left, bottom - top), color);
    }
    // At least a pixel thick.
    void drawLevel(double left, double right, double y, double thickness, const QColor& color) {
        const double half = std::max(thickness, pixel_) / 2;
        fill(left, y - half, right, y + half, color);
    }
    // Two of them, with a gap that shows.
    void drawTwoLevels(double left, double right, double y, double thickness, const QColor& color) {
        const double apart = std::max(thickness, pixel_);
        drawLevel(left, right, y - apart, thickness, color);
        drawLevel(left, right, y + apart, thickness, color);
    }
    void drawPattern(double left, double right, double y, double thickness, const QColor& color,
                     const QList<qreal>& pattern, Qt::PenCapStyle cap = Qt::FlatCap) {
        if (right <= left)
            return;
        QPen pen(color, std::max(thickness, pixel_), Qt::SolidLine, cap);
        pen.setDashPattern(pattern); // in units of the width
        painter_.setPen(pen);
        painter_.setRenderHint(QPainter::Antialiasing, true);
        painter_.drawLine(QLineF(left, y, right, y));
        painter_.setRenderHint(QPainter::Antialiasing, false);
    }
    void drawWave(double left, double right, double y, double height, const QColor& color) {
        const double half = std::max(height, 2 * pixel_) / 2;
        const auto count = static_cast<int>(std::ceil((right - left) / (2 * half)));
        QPolygonF points;
        for (int i = 0; i < count; ++i)
            points << QPointF(left + 2 * half * i, i % 2 != 0 ? y - half : y + half);
        points << QPointF(right, y);
        painter_.setPen(QPen(color, std::max(height / 3, pixel_)));
        painter_.setRenderHint(QPainter::Antialiasing, true);
        painter_.drawPolyline(points);
        painter_.setRenderHint(QPainter::Antialiasing, false);
    }

    void drawUnderline(const Stretch& at, UnderlineStyle style, const QColor& color) {
        const bool isShifted = at.look->props->verticalPosition.value_or(VerticalPosition::Baseline) !=
                               VerticalPosition::Baseline;
        const double size = isShifted ? at.size * 1.5 : at.size; // that of the text around it
        const double y = baseline_ + size * 0.12, thickness = size / 20;
        switch (style) {
        case UnderlineStyle::None:
            break;
        case UnderlineStyle::Words:
            if (at.isSpace)
                break;
            [[fallthrough]];
        case UnderlineStyle::Single:
            drawLevel(at.left, at.right, y, thickness, color);
            break;
        case UnderlineStyle::Double:
            drawTwoLevels(at.left, at.right, y, thickness, color);
            break;
        case UnderlineStyle::Thick:
            drawLevel(at.left, at.right, y, 2 * thickness, color);
            break;
        case UnderlineStyle::Dotted:
            drawPattern(at.left, at.right, y, thickness, color, {1, 1});
            break;
        case UnderlineStyle::Dashed:
            drawPattern(at.left, at.right, y, thickness, color, {4, 2});
            break;
        case UnderlineStyle::DotDash:
            drawPattern(at.left, at.right, y, thickness, color, {4, 2, 1, 2});
            break;
        case UnderlineStyle::Wave:
            drawWave(at.left, at.right, y, 2 * thickness, color);
            break;
        }
    }

    // Lines under and through a stretch. A line for a tracked change is a second one if the text has one.
    void drawMarks(const Stretch& at) {
        const RunProps& props = *at.look->props;
        const RevisionMarks* marks = at.look->marks.get();
        const QColor color = textColor(*at.look);
        const bool isInserted = marks && marks->inserted, isDeleted = marks && marks->deleted;

        const Underline underline = props.underline.value_or(Underline{UnderlineStyle::None, {}});
        const bool isUnderlined = underline.style != UnderlineStyle::None;
        if (isInserted)
            drawUnderline(at, isUnderlined ? UnderlineStyle::Double : UnderlineStyle::Single,
                          authorColor(marks->inserted));
        else if (isUnderlined)
            drawUnderline(at, underline.style,
                          underline.color.automatic ? color : QColor::fromRgb(underline.color.rgb));
        else if (at.look->missingTarget)
            drawUnderline(at, UnderlineStyle::Wave, color);

        const bool isDouble = props.doubleStrike.value_or(false);
        const bool isStruck = isDouble || props.strike.value_or(false);
        const double y = baseline_ - at.strikeAt, thickness = at.size / 20;
        const QColor through = isDeleted ? authorColor(marks->deleted) : color;
        if (isDouble || (isDeleted && isStruck))
            drawTwoLevels(at.left, at.right, y, thickness, through);
        else if (isDeleted || isStruck)
            drawLevel(at.left, at.right, y, thickness, through);
    }

    void drawLeader(TabLeader leader, const Stretch& at) {
        const QColor color = textColor(*at.look);
        const double size = at.size, middle = baseline_ - size * 0.25;
        // Dots of all lines stand below one another, and none is cut.
        const double period = std::max(size * 0.3, 3 * pixel_), dot = std::max(size * 0.1, pixel_);
        const double first = std::ceil((at.left + dot) / period) * period;
        const auto drawDots = [&](double y) {
            drawPattern(first, at.right - dot, y, dot, color, {0.01, period / dot - 0.01}, Qt::RoundCap);
        };
        switch (leader) {
        case TabLeader::None:
            break;
        case TabLeader::Dot:
            drawDots(baseline_ - dot / 2);
            break;
        case TabLeader::MiddleDot:
            drawDots(middle);
            break;
        case TabLeader::Hyphen:
            drawPattern(first, at.right - dot, middle, size * 0.06, color, {3, 3});
            break;
        case TabLeader::Underscore:
            drawLevel(at.left, at.right, baseline_ + size * 0.12, size / 20, color);
            break;
        case TabLeader::Heavy:
            drawLevel(at.left, at.right, baseline_ + size * 0.12, size / 10, color);
            break;
        }
    }

    // The grey box for an image or opaque content.
    void drawBox(const LinePart& part) {
        if (part.kind != LinePart::Kind::Object)
            return;
        double top = baseline_ - toPoints(part.height), bottom = baseline_;
        if (fragment_->content) {
            const std::vector<InlineItem>& items = fragment_->content->items;
            const auto item = std::ranges::lower_bound(items, part.begin, {}, &InlineItem::offset);
            if (item->kind == InlineItem::Kind::Note)
                return;
            if (item->kind == InlineItem::Kind::Opaque) {
                top = textTop_;
                bottom = textBottom_;
            }
        }
        const double left = toPoints(left_ + part.x), right = left + toPoints(part.width);
        const QColor frame = QColor::fromRgb(boxFrame);
        fill(left, top, right, bottom, frame);
        const double edge = std::max(0.5, pixel_);
        if (right - left > 2 * edge && bottom - top > 2 * edge)
            fill(left + edge, top + edge, right - edge, bottom - edge, QColor::fromRgb(boxFill));
    }

    QPainter& painter_;
    const PageLayout& page_;
    const PaintOptions& options_;
    Known& known_;
    double pixel_ = 1; // the size of one, in points

    // The line being drawn, in points on the page.
    const Fragment* fragment_ = nullptr;
    const Line* line_ = nullptr;
    Emu left_ = 0; // of its region
    Emu end_ = 0;  // see shownEnd()
    bool isRight_ = false;
    double top_ = 0, baseline_ = 0, textTop_ = 0, textBottom_ = 0;
    SpanLook labelLook_;
};

PagePainter::PagePainter() : known_(std::make_unique<Known>()) {}
PagePainter::~PagePainter() = default;

void PagePainter::paint(QPainter& painter, const PageLayout& page, const PaintOptions& options) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false); // of edges; text is always smooth
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    if (options.area) {
        const Rect& area = *options.area;
        painter.setClipRect(
            QRectF(toPoints(area.x), toPoints(area.y), toPoints(area.width), toPoints(area.height)),
            Qt::IntersectClip);
    }
    Drawing(painter, page, options, *known_).run();
    painter.restore();
}

} // namespace de
