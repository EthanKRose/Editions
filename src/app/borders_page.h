#pragma once

#include "app/dialog_fields.h"
#include "core/model/properties.h"

#include <QString>
#include <QWidget>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace de {

// The part of a dialog with borders and shading, for paragraphs and for tables.
class BordersPage : public QWidget {
    Q_OBJECT

public:
    struct Line {
        QString name;              // with a mnemonic
        std::optional<Border> now; // empty: mixed
        Emu space = 0;             // to the text, for a new border
        bool isThere = true;       // else it cannot be used
    };
    BordersPage(const std::vector<Line>& lines, const std::optional<Shading>& shading);

    // What the user has changed.
    std::optional<Border> changed(std::size_t line) const; // by its index
    // Of a line that is mixed and stays so, one of its borders, `now`: its new look if the user has changed
    // the style, width or color of all. Empty for other lines, and where there is no border.
    std::optional<Border> changedPart(std::size_t line, const Border& now) const;
    bool hasChangedParts() const; // whether that can give anything
    std::optional<Shading> shading() const;

private:
    // What a border has that is new, unless the fields say otherwise.
    static constexpr Border newBorder{BorderStyle::Single, 4, 0, {}};
    void enableLines(); // the fields for borders, if there is one
    Border withChanges(Border border) const;
    struct Shown {
        Line line;
        CheckField* check = nullptr;
    };
    std::vector<Shown> lines_;
    ValueBox<BorderStyle>* style_;
    ValueBox<std::uint32_t>* width_;
    ColorBox* color_;
    ColorBox* shading_;
};

} // namespace de
