#pragma once

#include "app/dialog_fields.h"
#include "core/commands/props_patch.h"
#include "core/model/properties.h"

#include <QWidget>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

class QListWidget;
class QPushButton;

namespace de {

// The part of the paragraph dialog with the tab stops. If they are not the same everywhere, it begins without
// any, and what is set is added to those there are.
class TabStopsPage : public QWidget {
    Q_OBJECT

public:
    TabStopsPage(const std::optional<std::vector<TabStop>>& now, bool isRightToLeft);

    std::vector<TabStop> changes() const; // for changeTabStops()
    // Takes along a position that is typed but not set. False if that is no number.
    bool finish();
    NumberField& position() { return *position_; }

Q_SIGNALS:
    void changed();
    void refused(); // position() is no number

private:
    void set();
    void remove();
    double toUnits(Emu length) const;
    void show(std::optional<Emu> chosen = {}); // the list
    void showChosen();

    std::map<Emu, TabStop> first_, now_;
    LengthUnit unit_;
    NumberField* position_;
    ValueBox<TabKind>* kind_;
    ValueBox<TabLeader>* leader_;
    QListWidget* list_;
    QPushButton *remove_, *removeAll_;
};

// The part with borders and shading.
class BordersPage : public QWidget {
    Q_OBJECT

public:
    explicit BordersPage(const ParagraphProps& now);
    void addTo(ParagraphPropsPatch& patch) const;

private:
    // What a border has that is new, unless the fields say otherwise.
    static constexpr Border newBorder{BorderStyle::Single, 4, 0, {}};
    void enableLines(); // the fields for borders, if there is one
    using Side = std::optional<Border> ParagraphProps::*;
    struct Line {
        Side side = nullptr;
        std::optional<Border> now;
        CheckField* check = nullptr;
    };
    std::vector<Line> lines_;
    ValueBox<BorderStyle>* style_;
    ValueBox<std::uint32_t>* width_;
    ColorBox* color_;
    ColorBox* shading_;
};

} // namespace de
