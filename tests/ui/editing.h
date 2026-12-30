#pragma once

#include "app/action_registry.h"
#include "app/main_window.h"
#include "app/page_canvas.h"
#include "layout/geometry.h"
#include "ui/window_test.h"

#include <QAction>
#include <QColor>
#include <QImage>
#include <QKeyCombination>
#include <QKeySequence>
#include <QMouseEvent>
#include <QTest>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

// What the tests that edit in a window share.
namespace de::test {

// The text of the body, with a bar between paragraphs.
inline QString textOf(MainWindow& window) {
    QString result;
    for (const Leaf& leaf : Leaves(window.session().editor().document()).all)
        if (leaf.paragraph)
            result += (result.isNull() ? QString("") : QString("|")) +
                      QString::fromStdU16String((*leaf.paragraph)->text);
    return result;
}

inline Document text(std::initializer_list<std::u16string> paragraphs) {
    std::vector<Block> list;
    for (const std::u16string& each : paragraphs) {
        Paragraph made = p(each);
        made.id = {list.size() + 1};
        list.push_back(block(std::move(made)));
    }
    return withBody(pages(p()), BlockList(list));
}

inline Position at(std::uint64_t paragraph, std::uint32_t offset) { return {{paragraph}, offset}; }

// Presses the keys that this platform has for something. False if it has none.
inline bool press(MainWindow& window, QKeySequence::StandardKey key) {
    const QList<QKeySequence> keys = QKeySequence::keyBindings(key);
    if (keys.isEmpty())
        return false;
    QTest::keyClick(&window.canvas(), keys.front()[0].key(), keys.front()[0].keyboardModifiers());
    return true;
}
inline void press(MainWindow& window, Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
    QTest::keyClick(&window.canvas(), key, modifiers);
}
// Keys of their own, such as Copy, have no character, and QTest::keyClick() would warn about that. With Ctrl
// and Alt it would give the letter as text, which a keyboard does only where AltGr types one with that key.
inline void press(QWidget* widget, QKeyCombination keys) {
    if (keys.key() >= Qt::Key_Back ||
        keys.keyboardModifiers().testFlags(Qt::ControlModifier | Qt::AltModifier))
        QTest::sendKeyEvent(QTest::Click, widget, keys.key(), QString(), keys.keyboardModifiers());
    else
        QTest::keyClick(widget, keys.key(), keys.keyboardModifiers());
}
inline void press(MainWindow& window, const char* action) {
    for (const ActionRegistry::Entry& entry : window.registry().entries())
        if (entry.id == QLatin1String(action)) {
            press(&window.canvas(), entry.action->shortcuts().front()[0]);
            return;
        }
    QFAIL(action);
}
inline void type(MainWindow& window, const QString& typed) { QTest::keyClicks(&window.canvas(), typed); }

inline const Selection& selection(MainWindow& window) { return window.session().editor().selection(); }
inline Position head(MainWindow& window) { return selection(window).head; }

// Where a caret is in the viewport; empty if it is nowhere.
inline QRectF placeOf(MainWindow& window, const Caret& caret) {
    const auto found = Geometry(window.session().layout().state()).caretRect(caret);
    if (!found)
        return {};
    const double scale = window.canvas().zoom() * 96 / 72;
    const QPointF corner = window.canvas().pageRect(found->page).topLeft();
    return {corner + QPointF(toPoints(found->rect.x), toPoints(found->rect.y)) * scale,
            QSizeF(1, toPoints(found->rect.height) * scale)};
}
// A point just behind this place in the text: in the left half of the letter there.
inline QPoint pointAt(MainWindow& window, Position position) {
    const QRectF place = placeOf(window, {position, Affinity::After});
    return (place.center() + QPointF(1, 0)).toPoint();
}
inline void click(MainWindow& window, Position position, Qt::KeyboardModifiers modifiers = {}) {
    QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, modifiers, pointAt(window, position));
}
// With a time of its own, so that no pause of the machine counts.
inline void send(MainWindow& window, QEvent::Type type, QPointF place, std::uint64_t time) {
    const bool isMove = type == QEvent::MouseMove, isRelease = type == QEvent::MouseButtonRelease;
    QMouseEvent event(type, place, window.canvas().viewport()->mapToGlobal(place),
                      isMove ? Qt::NoButton : Qt::LeftButton, isRelease ? Qt::NoButton : Qt::LeftButton, {});
    event.setTimestamp(time);
    QCoreApplication::sendEvent(window.canvas().viewport(), &event);
}
inline void doubleClick(MainWindow& window, Position position, bool isHeld = false) {
    const QPoint place = pointAt(window, position);
    send(window, QEvent::MouseButtonPress, place, 1000);
    send(window, QEvent::MouseButtonRelease, place, 1010);
    send(window, QEvent::MouseButtonDblClick, place, 1020);
    if (!isHeld)
        send(window, QEvent::MouseButtonRelease, place, 1030);
}

inline QImage shown(MainWindow& window) {
    return window.canvas().viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
}
inline QColor colorAt(const QImage& image, QPointF place) {
    return image.pixelColor((place * image.devicePixelRatio()).toPoint());
}
// Whether the caret is painted at its place, all the way down.
inline bool showsCaret(MainWindow& window, const QColor& color = Qt::black) {
    const QRectF place = placeOf(window, window.canvas().caret());
    if (place.isNull())
        return false;
    const QImage image = shown(window);
    for (const double part : {0.1, 0.5, 0.9})
        if (colorAt(image, {std::round(place.x()) + 0.1, place.top() + place.height() * part}) != color)
            return false;
    return true;
}

inline bool isVisible(MainWindow& window, Position position) {
    const QRectF place = placeOf(window, {position, Affinity::Before});
    return !place.isNull() && window.canvas().viewport()->rect().toRectF().contains(place);
}

inline Ref<Paragraph> paragraph(MainWindow& window, std::size_t index) {
    return *Leaves(window.session().editor().document()).all.at(index).paragraph;
}

} // namespace de::test
