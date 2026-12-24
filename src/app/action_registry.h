#pragma once

#include "app/look_reader.h"
#include "core/commands/find.h"
#include "core/commands/format.h"

#include <QKeySequence>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <vector>

class QAction;
class QMenu;

namespace de {

class DocumentSession;
class PageCanvas;

// The one table of what the user can do from a menu (docs/SPEC.md 10). The menus are built from it, and tests
// read it. Owns the actions and their menus through Qt's parent-child system.
class ActionRegistry : public QObject {
    Q_OBJECT

public:
    struct Entry {
        QString id, menu; // the menu by its title, with its mnemonic
        QAction* action = nullptr;
        std::function<bool()> isEnabled = {};                // empty: always
        std::function<bool(const TextLook&)> isChecked = {}; // empty: it is no switch
        bool startsGroup = false;                            // in the menu
    };

    // Both must outlive the registry's last use of them.
    ActionRegistry(DocumentSession& session, PageCanvas& canvas, QObject* parent = nullptr);

    const std::vector<Entry>& entries() const { return entries_; } // in the order of the menus
    QAction* action(const char* id) const;                         // there must be one
    void refresh(); // asks which actions can be used now, and which are switched on
    const TextLook& look() const { return look_.look(); } // of the selection

Q_SIGNALS:
    void refreshed();
    void toolbarWanted(); // the focus in it
    void findBarWanted(bool withReplace);
    void matchWanted(de::FindDirection direction);

private:
    // The menu of an entry with choices.
    struct Choice {
        QAction* action = nullptr;
        std::function<bool(const TextLook&)> isChecked;
    };

    // The entry is valid until the next one is added.
    Entry& add(const char* id, const QString& menu, const QString& text, const QList<QKeySequence>& keys,
               const std::function<void()>& run, std::function<bool()> isEnabled = {});
    void addFinding();    // to the menu Edit
    void addDialogs();    // the menu Format: dialogs,
    void addText();       // characters,
    void addParagraphs(); // paragraphs and lists,
    void addPictures();   // and a picture
    void addTables();     // the menu Table
    void addPages();      // the menu Page
    void askForPages();
    void askForNewTable();
    void askForTable();
    void askForFont();
    void askForParagraph();
    void askForStyles();
    // An entry whose menu has choices. By key it opens at the caret.
    QMenu* addMenu(const char* id, const QString& text, const QKeySequence& keys);
    QAction* addChoice(QMenu* menu, const QString& text, std::function<bool(const TextLook&)> isChecked,
                       const std::function<void()>& run);
    void readClipboard(); // what it has, only when that changes: on X11 another app has to answer
    void showState();

    DocumentSession& session_;
    PageCanvas& canvas_;
    bool canPaste_ = false, canPastePlain_ = false;
    bool isInTable_ = false; // the selection
    std::vector<Entry> entries_;
    std::vector<Choice> choices_;
    LookReader look_;
};

} // namespace de
