#pragma once

#include "core/commands/format.h"
#include "core/edit/editor.h"
#include "core/model/document.h"
#include "core/model/properties.h"

#include <QObject>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

class QAction;

namespace de {

class DocumentSession;
class PageCanvas;

// The one table of what the user can do from a menu (docs/SPEC.md 10). The menus are built from it, and tests
// read it. Owns the actions through Qt's parent-child system.
class ActionRegistry : public QObject {
    Q_OBJECT

public:
    struct Entry {
        QString id, menu; // the menu by its title, with its mnemonic
        QAction* action = nullptr;
        std::function<bool()> isEnabled;                     // empty: always
        std::function<bool(const SelectionLook&)> isChecked; // empty: it is no switch
    };

    // Both must outlive the registry's last use of them.
    ActionRegistry(DocumentSession& session, PageCanvas& canvas, QObject* parent = nullptr);

    const std::vector<Entry>& entries() const { return entries_; } // in the order of the menus
    void refresh(); // asks which actions can be used now, and which are switched on

private:
    void readClipboard(); // what it has, only when that changes: on X11 another app has to answer

    DocumentSession& session_;
    struct Seen { // what the look depends on: parts of one version are equal if they are the same object
        Selection selection;
        Ref<RunProps> typingProps;
        Ref<StoryMap> stories;
        Ref<StyleSheet> styles;
        bool operator==(const Seen&) const = default;
    };
    std::optional<Seen> seen_;
    SelectionLook look_;
    bool canPaste_ = false, canPastePlain_ = false;
    std::vector<Entry> entries_;
};

} // namespace de
