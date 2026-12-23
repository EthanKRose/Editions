#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <vector>

class QAction;

namespace de {

class PageCanvas;

// The one table of what the user can do from a menu (docs/SPEC.md 10). The menus are built from it, and tests
// read it. Owns the actions through Qt's parent-child system.
class ActionRegistry : public QObject {
    Q_OBJECT

public:
    struct Entry {
        QString id, menu; // the menu by its title, with its mnemonic
        QAction* action = nullptr;
        std::function<bool()> isEnabled; // empty: always
    };

    // The canvas must outlive the registry's last use of it.
    explicit ActionRegistry(PageCanvas& canvas, QObject* parent = nullptr);

    const std::vector<Entry>& entries() const { return entries_; } // in the order of the menus
    void refresh();                                                // asks which actions can be used now

private:
    std::vector<Entry> entries_;
};

} // namespace de
