#pragma once

#include "core/commands/props_patch.h"
#include "core/model/properties.h"
#include "core/style/stylesheet.h"

#include <QColor>
#include <QIcon>
#include <QString>

#include <optional>
#include <string>
#include <utility>
#include <vector>

class QWidget;

namespace de {

// The values that menus and dialogs offer, with their names for the user. Plain data.

// For text, borders and shading. The first is Automatic.
std::vector<std::pair<QString, Color>> namedColors();
// The colors that .docx knows for a marker. The first is None.
std::vector<std::pair<QString, Highlight>> namedHighlights();
// Of lines, as multiples.
std::vector<std::pair<QString, LineSpacing>> namedSpacings();

// The name of a style for the user. Files have those of the built-in ones in small letters.
QString nameOf(const Style& style);

// The same for the text of all scripts.
RunPropsPatch fontPatch(const std::u16string& name);
RunPropsPatch sizePatch(Emu size);
RunPropsPatch boldPatch(bool isOn);
RunPropsPatch italicPatch(bool isOn);
std::optional<Emu> sizeFrom(const QString& text); // of a font, in the half points that files know
QString sizeRule();                               // says what sizeFrom() takes

// How a color is painted; not valid if it is automatic.
QColor toQColor(const Color& color);
// A square of the color, framed so that any can be seen; without a color, a crossed one.
QIcon swatch(const QColor& color);
// Lets the user pick any color. Nothing if that is cancelled.
std::optional<Color> pickColor(const Color& now, QWidget* parent);

} // namespace de
