#pragma once

#include <QColor>
#include <QIcon>

namespace de {

// The icon of an action, by its ID in the ActionRegistry; empty if there is none for it. Drawn as lines in
// the color that text on buttons has at that moment, so it can be read in light and dark mode, and at any
// size. With a color, textColor and highlight have a bar in it.
QIcon iconOf(const char* id, const QColor& color = {});

} // namespace de
