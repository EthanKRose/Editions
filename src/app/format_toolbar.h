#pragma once

#include "core/commands/format.h"
#include "core/model/properties.h"

#include <QToolBar>

class QComboBox;

namespace de {

class ActionRegistry;
class DocumentSession;
class FontBox;
class PageCanvas;

// The one toolbar: boxes for the style, the font and its size, and buttons for actions of the registry. It
// shows the look of the selection, and nothing where that is mixed. Using a control changes only its own
// property and gives the focus back to the text; Escape does that without a change.
class FormatToolbar : public QToolBar {
    Q_OBJECT

public:
    // All must outlive it.
    FormatToolbar(ActionRegistry& actions, DocumentSession& session, PageCanvas& canvas,
                  QWidget* parent = nullptr);

    void takeFocus(); // to the first box
    bool eventFilter(QObject* watched, QEvent* event) override;

Q_SIGNALS:
    void message(const QString& text); // why what was typed is not taken

private:
    void addTableButton();
    void refresh(); // shows the look, but not in a box that somebody types in
    void showText(QComboBox& box);
    void showStyles(); // those to choose from, and the one of the selection
    void showColors();
    void applyStyle(int index);
    void applyFont();
    void applySize();
    void leave(); // to the text

    ActionRegistry& actions_;
    DocumentSession& session_;
    PageCanvas& canvas_;
    QComboBox* style_;
    FontBox* font_;
    QComboBox* size_;
    // What the boxes show now.
    struct Shown {
        Ref<StyleSheet> sheet;
        std::optional<StyleId> style;
    };
    std::optional<Shown> shownStyle_;
    std::optional<Color> shownColor_;
    std::optional<Highlight> shownHighlight_;
};

} // namespace de
