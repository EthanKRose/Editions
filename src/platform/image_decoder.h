#pragma once

#include "core/base/result.h"

#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <span>
#include <stop_token>
#include <vector>

namespace de {

// Pictures from files, which are hostile input (docs/SPEC.md 8.6): PNG, JPEG, GIF, BMP, and WebP if this Qt
// can. The format is recognised by the content, and nothing else gets to a decoder of Qt. All of this may be
// called on any thread.

// The variable of the environment that keeps Qt from splitting the work on one picture (scaling it, another
// format of its pixels) over up to eight threads of its own. We decode on one thread, which must leave the
// others to typing, and it takes no longer. Qt reads it once, so set it before the first picture. Qt does not
// document it; it is in QtGui's qtGuiThreadPool() of 6.8 and 6.12. It counts for drawing as well.
inline constexpr const char* noImageThreads = "QT_NO_GUI_THREADPOOL";

// Of one picture, which is one media part of a document.
inline constexpr std::size_t mostImageBytes = std::size_t{256} * 1024 * 1024;

// What the header says. The picture is as it is shown, so a photo that was taken upright is higher than wide.
struct ImageInfo {
    std::uint32_t width = 0, height = 0;
    double dpiX = 96, dpiY = 96; // 96 if the file has no resolution, or one that makes no sense
};
// Decodes nothing. Fails for what is no picture, and for more bytes or pixels than are allowed.
Result<ImageInfo> readImageInfo(std::span<const std::byte> bytes);

// Not larger than `atMost`, each side by itself, nor than it is; premultiplied if it is transparent. Of an
// animation, the first picture. Null if that does not work, or soon after a stop is requested.
QImage decodeImage(std::span<const std::byte> bytes, QSize atMost, const std::stop_token& stop = {});

// The picture as a PNG file. Empty if that does not work or would be too large, or after a stop.
std::vector<std::byte> toPng(const QImage& image, const std::stop_token& stop = {});

// Whether the path is that of a network share, or a link in it goes to one. Finds that out without asking the
// share, because Windows would log in there. Also true if the links have no end.
bool leadsToShare(const QString& path);

// All of a regular file; nothing else is opened. Whether it is a picture is for readImageInfo().
// Fails soon after a stop is requested.
Result<std::vector<std::byte>> readImageFile(const QString& path, const std::stop_token& stop = {});

// Their names for the user, which in lower case are the ends of file names.
QStringList readableImageFormats();

} // namespace de
