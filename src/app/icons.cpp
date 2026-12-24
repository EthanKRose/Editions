#include "app/icons.h"

#include <QGuiApplication>
#include <QIconEngine>
#include <QLatin1StringView>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <iterator>

namespace de {

namespace {

// Our own drawings, on a square of 20 by 20 with y down. A path is made of moves (M), lines (L), curves (C)
// and ends of closed figures (Z), as in SVG, with single spaces.
struct Drawing {
    const char* id;
    const char* lines;      // drawn with a pen
    const char* areas = ""; // filled
    double thickness = 1.5; // of the pen
    bool hasBar = false;    // for a color, at the bottom
};
constexpr Drawing drawings[] = {
    {"copyFormat", "M 4 3 L 14 3 L 14 7 L 4 7 Z M 14 5 L 17 5 L 17 10 L 10 10 L 10 12",
     "M 8.6 11.5 L 11.4 11.5 L 11.4 18 L 8.6 18 Z"},
    {"clearFormat", "M 3 3.5 L 13 3.5 M 8 3.5 L 6.5 13 M 11.5 11.5 L 17 17 M 17 11.5 L 11.5 17"},
    {"bold",
     "M 6 3.5 L 10.5 3.5 C 14.5 3.5 14.5 9.6 10.5 9.6 L 6 9.6 Z M 6 9.6 L 11.3 9.6 C 15.8 9.6 15.8 16.5 11.3 "
     "16.5 L 6 16.5 Z",
     "", 2.4},
    {"italic", "M 8.5 3.5 L 14.5 3.5 M 5.5 16.5 L 11.5 16.5 M 11.7 3.5 L 8.3 16.5", "", 1.7},
    {"underline", "M 6 2.5 L 6 8.5 C 6 14 14 14 14 8.5 L 14 2.5 M 4.5 17 L 15.5 17", "", 1.7},
    {"textColor", "M 5 13 L 10 2.5 L 15 13 M 6.8 9.5 L 13.2 9.5", "", 1.7, true},
    {"highlight", "M 12.5 2.5 L 16.5 6.5 L 9.5 13 L 5.5 13 L 5.5 9.5 Z M 9.5 5.5 L 13.5 9.5", "", 1.5, true},
    {"alignLeft", "M 3 4 L 17 4 M 3 8 L 12 8 M 3 12 L 17 12 M 3 16 L 12 16"},
    {"alignCenter", "M 3 4 L 17 4 M 5.5 8 L 14.5 8 M 3 12 L 17 12 M 5.5 16 L 14.5 16"},
    {"alignRight", "M 3 4 L 17 4 M 8 8 L 17 8 M 3 12 L 17 12 M 8 16 L 17 16"},
    {"justify", "M 3 4 L 17 4 M 3 8 L 17 8 M 3 12 L 17 12 M 3 16 L 17 16"},
    {"lineSpacing",
     "M 9 4 L 17 4 M 9 10 L 17 10 M 9 16 L 17 16 M 4.5 4 L 4.5 16 M 2.3 6.3 L 4.5 4 L 6.7 6.3 M 2.3 13.7 L "
     "4.5 16 L 6.7 13.7"},
    {"bulletList", "M 8 4 L 17 4 M 8 10 L 17 10 M 8 16 L 17 16",
     "M 2.5 2.7 L 5.1 2.7 L 5.1 5.3 L 2.5 5.3 Z M 2.5 8.7 L 5.1 8.7 L 5.1 11.3 L 2.5 11.3 Z M 2.5 14.7 L 5.1 "
     "14.7 L 5.1 17.3 L 2.5 17.3 Z"},
    {"numberedList",
     "M 9 4 L 17 4 M 9 10 L 17 10 M 9 16 L 17 16 M 2.8 2.7 L 4.3 1.8 L 4.3 6.2 M 2.4 8.6 C 2.8 7.2 5.6 7.4 "
     "5.3 9.1 C 5.1 10.2 3 10.9 2.5 12.2 L 5.6 12.2 M 2.5 13.9 L 5.3 13.9 L 3.9 15.6 C 6.2 15.6 6 18.3 3.9 "
     "18.3 C 3.2 18.3 2.7 18.1 2.3 17.7",
     "", 1.3},
    {"multilevelList", "M 6 4 L 17 4 M 10 10 L 17 10 M 14 16 L 17 16",
     "M 1.7 2.7 L 4.3 2.7 L 4.3 5.3 L 1.7 5.3 Z M 5.7 8.7 L 8.3 8.7 L 8.3 11.3 L 5.7 11.3 Z M 9.7 14.7 L "
     "12.3 14.7 L 12.3 17.3 L 9.7 17.3 Z"},
    {"indentLess", "M 3 3 L 17 3 M 10 8 L 17 8 M 10 12 L 17 12 M 3 17 L 17 17 M 7.5 10 L 2.8 10 M 5 7.5 L "
                   "2.5 10 L 5 12.5"},
    {"indentMore", "M 3 3 L 17 3 M 10 8 L 17 8 M 10 12 L 17 12 M 3 17 L 17 17 M 2.5 10 L 7.2 10 M 5 7.5 L "
                   "7.5 10 L 5 12.5"},
    {"insertImage",
     "M 11 4 L 2.5 4 L 2.5 16.5 L 17 16.5 L 17 9.5 M 2.5 14 L 7 9 L 10.5 13 L 12.5 11 L 17 15 M 15.5 1.5 L "
     "15.5 7.5 M 12.5 4.5 L 18.5 4.5"},
    {"insertTable",
     "M 2.5 3.5 L 17.5 3.5 L 17.5 16.5 L 2.5 16.5 Z M 2.5 12 L 17.5 12 M 7.5 7.5 L 7.5 16.5 M 12.5 7.5 L "
     "12.5 16.5",
     "M 2.5 3.5 L 17.5 3.5 L 17.5 7.5 L 2.5 7.5 Z"},
    {"image", "M 2.5 3.5 L 17.5 3.5 L 17.5 16.5 L 2.5 16.5 Z M 2.5 14 L 7.5 9 L 11 13 L 13 11 L 17.5 15",
     "M 12.2 5.8 L 14.8 5.8 L 14.8 8.4 L 12.2 8.4 Z"},
};

QPainterPath pathOf(const char* text) {
    QPainterPath result;
    const QStringList words = QString::fromLatin1(text).split(QChar(' '), Qt::SkipEmptyParts);
    auto word = words.begin();
    const auto point = [&word] {
        const double x = (word++)->toDouble(); // in any language, unlike strtod()
        return QPointF(x, (word++)->toDouble());
    };
    while (word != words.end()) {
        const QChar kind = (word++)->front();
        if (kind == QChar('M')) {
            result.moveTo(point());
        } else if (kind == QChar('L')) {
            result.lineTo(point());
        } else if (kind == QChar('C')) {
            const QPointF first = point(), second = point();
            result.cubicTo(first, second, point());
        } else {
            result.closeSubpath();
        }
    }
    return result;
}

class LineIcon final : public QIconEngine {
public:
    LineIcon(const Drawing& drawing, const QColor& color) : drawing_(drawing), color_(color) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State /*state*/) override {
        const QColor ink = QGuiApplication::palette().color(
            mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active,
            mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::ButtonText);
        const double size = std::min(rect.width(), rect.height());
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(rect.center() + QPointF(0.5, 0.5) - QPointF(size, size) / 2);
        painter->scale(size / 20, size / 20);
        painter->strokePath(pathOf(drawing_.lines),
                            QPen(ink, drawing_.thickness, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->fillPath(pathOf(drawing_.areas), ink);
        if (drawing_.hasBar) {
            const QRectF bar(3, 15.5, 14, 3);
            painter->fillRect(bar, color_.isValid() ? color_ : Qt::transparent);
            painter->setPen(QPen(ink, 0.7)); // so that any color can be seen on any ground
            painter->drawRect(bar);
        }
        painter->restore();
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap result(size);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return result;
    }
    QIconEngine* clone() const override { return new LineIcon(drawing_, color_); }

private:
    const Drawing& drawing_;
    QColor color_;
};

} // namespace

QIcon iconOf(const char* id, const QColor& color) {
    const auto* found = std::ranges::find(drawings, QLatin1StringView(id),
                                          [](const Drawing& each) { return QLatin1StringView(each.id); });
    if (found == std::end(drawings))
        return {};
    QIcon result(new LineIcon(*found, color));
    result.setIsMask(!found->hasBar); // macOS gives it the color of its menus
    return result;
}

} // namespace de
