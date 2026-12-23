#pragma once

namespace de {

// Makes the shape of text independent of the user's language settings. Qt chooses letter forms by the default
// QLocale, so this sets that to the C locale. Call it once at the start of a program, before any text is
// shaped. The user interface must then ask QLocale::system() for the user's number and date formats.
void useSameShapingEverywhere();

} // namespace de
