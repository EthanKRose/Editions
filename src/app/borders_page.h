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
    std::optional<Shading> shading() const;

private:
    // What a border has that is new, unless the fields say otherwise.
    static constexpr Border newBorder{BorderStyle::Single, 4, 0, {}};
    void enableLines(); // the fields for borders, if there is one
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
