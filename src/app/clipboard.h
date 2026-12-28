#pragma once

#include "core/commands/slice.h"
#include "io/rtf/rtf_importer.h"

#include <QByteArray>
#include <QMimeData>
#include <QString>
#include <QStringView>

#include <memory>
#include <optional>

namespace de {

// The clipboard of the system between windows of this process and with other apps (docs/SPEC.md 8). Others
// get RTF, made when one of them asks for it, and plain text. This process keeps the slice that was copied
// last, and finds it by a random number that is on the clipboard with the text, so never one of another run
// of the app. It lets go of the slice when something else comes to the clipboard. For the thread of the user
// interface.
//
// False if the slice is not there afterwards, because another program is using the clipboard.
bool copyToClipboard(Slice slice);

// The slice that is on the clipboard now; null if that is from elsewhere.
std::shared_ptr<const Slice> copiedSlice();

// What this system calls RTF on the clipboard, as Qt names it.
const QString& rtfFormat();
bool hasRtf(const QMimeData& data);
// The content that another program offers as RTF, made for this document. Null if there is none that can be
// read, or nothing in it, or if there is plain text as well that has characters which the RTF has lost. May
// throw std::bad_alloc.
std::optional<RtfPiece> rtfFrom(const QMimeData& data, const Document& target);

// Whether pasteText() refuses it for that.
bool isTooLongToPaste(QStringView text);

// What a paste has left out, also what `read` says is lost, in words for the user. Empty if that is nothing.
QString describe(const DropReport& dropped, const LossReport& read);

} // namespace de
