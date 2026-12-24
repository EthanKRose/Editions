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

} // namespace de
