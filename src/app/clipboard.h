#pragma once

#include "core/commands/slice.h"

#include <QString>

#include <memory>

namespace de {

// The clipboard of the system between windows of this process and with other apps (docs/SPEC.md 8). Others
// get plain text. This process keeps the slice that was copied last, and finds it by a random number that is
// on the clipboard with the text, so never one of another run of the app. It lets go of the slice when
// something else comes to the clipboard. For the thread of the user interface.
//
// False if the slice is not there afterwards, because another program is using the clipboard.
bool copyToClipboard(Slice slice);

// The slice that is on the clipboard now; null if that is from elsewhere.
std::shared_ptr<const Slice> copiedSlice();

// What a paste has left out, in words for the user. Empty if that is nothing.
QString describe(const DropReport& dropped);

} // namespace de
