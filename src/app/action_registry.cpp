#include "app/action_registry.h"

#include "app/page_canvas.h"

#include <QAction>
#include <QApplication>
#include <QKeySequence>
#include <QList>

#include <utility>

namespace de {

ActionRegistry::ActionRegistry(PageCanvas& canvas, QObject* parent) : QObject(parent) {
    const auto add = [this](const char* id, const QString& menu, const QString& text,
                            const QList<QKeySequence>& keys, const std::function<void()>& run,
                            std::function<bool()> isEnabled = {}) {
        auto* action = new QAction(text, this);
        action->setShortcuts(keys);
        if (run)
            connect(action, &QAction::triggered, this, run);
        entries_.push_back({QLatin1String(id), menu, action, std::move(isEnabled)});
        return action;
    };

    const QString file = tr("&File"), view = tr("&View");
    auto quitKeys = QKeySequence::keyBindings(QKeySequence::Quit);
    if (quitKeys.isEmpty()) // Windows has no standard Quit key
        quitKeys = {QKeySequence(Qt::CTRL | Qt::Key_Q)};
    const QAction* quit = add("quit", file, tr("&Quit"), quitKeys, {});
    entries_.back().action->setMenuRole(QAction::QuitRole);
    // Asks every window to close first; one that refuses keeps the app open. Queued, so that no window
    // closes inside its own menu's event handler.
    connect(quit, &QAction::triggered, qApp, &QApplication::quit, Qt::QueuedConnection);

    // On many keyboards, the plus without Shift is an equals sign.
    auto zoomInKeys = QKeySequence::keyBindings(QKeySequence::ZoomIn);
    if (const QKeySequence equals(Qt::CTRL | Qt::Key_Equal); !zoomInKeys.contains(equals))
        zoomInKeys += equals;
    add(
        "zoomIn", view, tr("Zoom &In"), zoomInKeys, [&canvas] { canvas.zoomIn(); },
        [&canvas] { return canvas.zoom() < PageCanvas::maxZoom; });
    add(
        "zoomOut", view, tr("Zoom &Out"), QKeySequence::keyBindings(QKeySequence::ZoomOut),
        [&canvas] { canvas.zoomOut(); }, [&canvas] { return canvas.zoom() > PageCanvas::minZoom; });
    add(
        "actualSize", view, tr("&Actual Size"), {QKeySequence(Qt::CTRL | Qt::Key_0)},
        [&canvas] { canvas.setZoom(1); }, [&canvas] { return canvas.zoom() != 1; });
    refresh();
}

void ActionRegistry::refresh() {
    for (const Entry& entry : entries_)
        if (entry.isEnabled)
            entry.action->setEnabled(entry.isEnabled());
}

} // namespace de
