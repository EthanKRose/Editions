#include "app/new_images.h"

#include "core/commands/images.h"
#include "platform/image_decoder.h"

#include <QByteArray>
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
    Result<Transaction> all = insertImage(context, images.front());
    Document document = context.document;
    Transaction last = all.ok() ? all.value() : Transaction();
    for (std::size_t i = 1; i < images.size() && all.ok(); ++i) {
        Result<Document> next = applyToCopy(document, last);
        if (!next.ok())
            return next.error();
        document = std::move(next).value();
        const Selection behind = last.selectionAfter.value_or(context.selection);
        Result<Transaction> made =
            insertImage({document, behind, context.tracking, context.author, context.clock, context.ids,
                         context.typingProps, context.wallClock},
                        images[i]);
        if (!made.ok())
            return made.error();
        last = std::move(made).value();
        Transaction& result = all.value();
        result.steps.insert(result.steps.end(), last.steps.begin(), last.steps.end());
        result.selectionAfter = last.selectionAfter;
    }
    return all;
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
    for (const QUrl& url : data.urls())
        if (url.isLocalFile() && url.host().isEmpty())
            result += url.toLocalFile();
    return result;
}

std::vector<std::byte> copiedBytes(const QMimeData& data) {
    const QStringList formats = pictureFormats(data);
    if (formats.isEmpty())
        return {};
    const QByteArray bytes = data.data(formats.front());
    const auto* first = reinterpret_cast<const std::byte*>(bytes.constData());
    return {first, first + bytes.size()};
}

} // namespace de
