#include "platform/shaping_locale.h"

#include <QLocale>

namespace de {

void useSameShapingEverywhere() { QLocale::setDefault(QLocale::c()); }

} // namespace de
