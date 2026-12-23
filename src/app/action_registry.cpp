#include "app/action_registry.h"

#include "app/document_session.h"
#include "app/page_canvas.h"
#include "core/commands/format.h"

#include <QAction>
#include <QApplication>
#include <QKeySequence>
#include <QList>

#include <utility>

namespace de {

ActionRegistry::ActionRegistry(DocumentSession& session, PageCanvas& canvas, QObject* parent)
    : QObject(parent), session_(session) {
    const auto add = [this](const char* id, const QString& menu, const QString& text,
                            const QList<QKeySequence>& keys, const std::function<void()>& run,
                            std::function<bool()> isEnabled = {}) {
        auto* action = new QAction(text, this);
        action->setShortcuts(keys);
        if (run)
            connect(action, &QAction::triggered, this, run);
        entries_.push_back({QLatin1String(id), menu, action, std::move(isEnabled), {}});
        return action;
    };

    const QString file = tr("&File"), edit = tr("&Edit"), view = tr("&View"), format = tr("F&ormat");
    auto quitKeys = QKeySequence::keyBindings(QKeySequence::Quit);
    if (quitKeys.isEmpty()) // Windows has no standard Quit key
        quitKeys = {QKeySequence(Qt::CTRL | Qt::Key_Q)};
    const QAction* quit = add("quit", file, tr("&Quit"), quitKeys, {});
    entries_.back().action->setMenuRole(QAction::QuitRole);
    // Asks every window to close first; one that refuses keeps the app open. Queued, so that no window
    // closes inside its own menu's event handler.
    connect(quit, &QAction::triggered, qApp, &QApplication::quit, Qt::QueuedConnection);

    add(
        "undo", edit, tr("&Undo"), QKeySequence::keyBindings(QKeySequence::Undo),
        [&canvas] { canvas.undo(); }, [&session] { return session.editor().undoLabel().has_value(); });
    add(
        "redo", edit, tr("&Redo"), QKeySequence::keyBindings(QKeySequence::Redo),
        [&canvas] { canvas.redo(); }, [&session] { return session.editor().redoLabel().has_value(); });
    add("selectAll", edit, tr("Select &All"), QKeySequence::keyBindings(QKeySequence::SelectAll),
        [&canvas] { canvas.selectAll(); });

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

    // A switch for the selected text, or at a caret for what is typed next.
    const auto addLook = [&](const char* id, const QString& text, QKeySequence::StandardKey key,
                             bool SelectionLook::* isOn, RunPropsPatch (*patchTo)(bool)) {
        QAction* action =
            add(id, format, text, QKeySequence::keyBindings(key), [&canvas, &session, isOn, patchTo] {
                const Leaves& leaves = *session.layout().state().leaves;
                canvas.run(
                    [&](const EditContext& context) {
                        return applyRunProps(context, patchTo(!(lookOf(context, leaves).*isOn)));
                    },
                    canvas.caret().affinity);
            });
        action->setCheckable(true);
        entries_.back().isChecked = [isOn](const SelectionLook& look) { return look.*isOn; };
    };
    addLook("bold", tr("&Bold"), QKeySequence::Bold, &SelectionLook::bold, [](bool isOn) {
        return RunPropsPatch().set(&RunProps::bold, isOn).set(&RunProps::boldComplex, isOn);
    });
    addLook("italic", tr("&Italic"), QKeySequence::Italic, &SelectionLook::italic, [](bool isOn) {
        return RunPropsPatch().set(&RunProps::italic, isOn).set(&RunProps::italicComplex, isOn);
    });
    addLook("underline", tr("&Underline"), QKeySequence::Underline, &SelectionLook::underline, [](bool isOn) {
        return RunPropsPatch().set(&RunProps::underline,
                                   {isOn ? UnderlineStyle::Single : UnderlineStyle::None, {}});
    });

    const auto addAlignment = [&](const char* id, const QString& text, Qt::Key key, Alignment alignment) {
        QAction* action = add(id, format, text, {QKeySequence(Qt::CTRL | key)}, [&canvas, alignment] {
            canvas.run(
                [alignment](const EditContext& context) {
                    return applyParagraphProps(
                        context, ParagraphPropsPatch().set(&ParagraphProps::alignment, alignment));
                },
                canvas.caret().affinity);
        });
        action->setCheckable(true);
        entries_.back().isChecked = [alignment](const SelectionLook& look) {
            return look.alignment == alignment;
        };
    };
    addAlignment("alignLeft", tr("Align &Left"), Qt::Key_L, Alignment::Start);
    addAlignment("alignCenter", tr("Align &Center"), Qt::Key_E, Alignment::Center);
    addAlignment("alignRight", tr("Align &Right"), Qt::Key_R, Alignment::End);
    addAlignment("justify", tr("&Justify"), Qt::Key_J, Alignment::Justify);
    refresh();
}

void ActionRegistry::refresh() {
    const SelectionLook look = lookOf(session_.editor().context(), *session_.layout().state().leaves);
    for (const Entry& entry : entries_) {
        if (entry.isEnabled)
            entry.action->setEnabled(entry.isEnabled());
        if (entry.isChecked)
            entry.action->setChecked(entry.isChecked(look));
    }
}

} // namespace de
