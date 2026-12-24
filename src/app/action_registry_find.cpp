// The entries of the ActionRegistry for find and replace.
#include "app/action_registry.h"

#include <QKeySequence>

namespace de {

void ActionRegistry::addFinding() {
    const QString edit = tr("&Edit");
    const auto keysFor = [](QKeySequence::StandardKey standard, const QKeySequence& other) {
        const QList<QKeySequence> keys = QKeySequence::keyBindings(standard);
        return keys.isEmpty() ? QList<QKeySequence>{other} : keys;
    };
    add("find", edit, tr("&Find…"), keysFor(QKeySequence::Find, {Qt::CTRL | Qt::Key_F}), [this] {
        Q_EMIT findBarWanted(false);
    }).startsGroup = true;
    add("findNext", edit, tr("Find &Next"), keysFor(QKeySequence::FindNext, {Qt::Key_F3}),
        [this] { Q_EMIT matchWanted(FindDirection::Forward); });
    add("findPrevious", edit, tr("Find Pre&vious"),
        keysFor(QKeySequence::FindPrevious, {Qt::SHIFT | Qt::Key_F3}),
        [this] { Q_EMIT matchWanted(FindDirection::Backward); });
#ifdef Q_OS_MACOS // where the other keys hide the app
    const QKeySequence replaceKeys(Qt::CTRL | Qt::SHIFT | Qt::Key_H);
#else // not those of the desktop, since KDE has Ctrl+R, which aligns text
    const QKeySequence replaceKeys(Qt::CTRL | Qt::Key_H);
#endif
    add("replace", edit, tr("R&eplace…"), {replaceKeys}, [this] { Q_EMIT findBarWanted(true); });
}

} // namespace de
