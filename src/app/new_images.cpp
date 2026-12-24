#include "app/new_images.h"

#include "app/one_step.h"
#include "core/commands/images.h"
#include "platform/image_decoder.h"

#include <QByteArray>
#include <QDir>
#include <QMimeData>
#include <QStringList>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace de {

namespace {

bool isImageFormat(const QString& name) { return name.startsWith(QLatin1String("image/")); }

// Those of ours that are there, the ones without loss first.
QStringList pictureFormats(const QMimeData& data) {
    QStringList result;
    for (const char* each : {"image/png", "image/bmp", "image/gif", "image/jpeg", "image/webp"})
        if (data.hasFormat(QLatin1String(each)))
            result += QLatin1String(each);
    return result;
}

} // namespace

Result<Image> newImage(std::vector<std::byte> bytes, const ImageRoom& room) {
    const Result<ImageInfo> info = readImageInfo(bytes);
    if (!info.ok())
        return info.error();
    const double width = info.value().width * 72.0 / info.value().dpiX;
    const double height = info.value().height * 72.0 / info.value().dpiY;
    const double fit = std::min({1.0, toPoints(room.width) / width, toPoints(room.height) / height});
    Image result;
    result.blob = Blob(std::move(bytes));
    result.pixelWidth = info.value().width;
    result.pixelHeight = info.value().height;
    result.width = std::max<Emu>(fromPoints(width * fit), 1);
    result.height = std::max<Emu>(fromPoints(height * fit), 1);
    return result;
}

Result<Transaction> insertAll(const EditContext& context, const std::vector<Image>& images) {
    std::vector<Command> commands;
    commands.reserve(images.size());
    for (const Image& image : images)
        commands.emplace_back([&image](const EditContext& now) { return insertImage(now, image); });
    return inOneStep(context, commands);
}

// X11 names the format that a program offers. Then the general one means that Qt decodes that itself, with
// any of its plugins, which must not happen for others than ours.
bool hasPicture(const QMimeData& data) {
    if (data.hasFormat(QStringLiteral("text/plain")))
        return false;
    const QStringList formats = data.formats();
    return !pictureFormats(data).isEmpty() ||
           (data.hasImage() && std::ranges::none_of(formats, isImageFormat));
}

QStringList localFiles(const QMimeData& data) {
    QStringList result;
    for (const QUrl& url : data.urls()) {
        const QString path = url.isLocalFile() ? QDir::fromNativeSeparators(url.toLocalFile()) : QString();
        if (!path.isEmpty() && !path.startsWith(QLatin1String("//"))) // also what a host becomes
            result += path;
    }
    return result;
}

std::optional<std::vector<std::byte>> copiedBytes(const QMimeData& data) {
    const QStringList formats = pictureFormats(data);
    if (formats.isEmpty())
        return {};
    const QByteArray bytes = data.data(formats.front());
    const auto* first = reinterpret_cast<const std::byte*>(bytes.constData());
    return std::vector<std::byte>(first, first + bytes.size());
}

} // namespace de
