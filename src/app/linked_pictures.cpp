#include "app/linked_pictures.h"

#include "app/document_session.h"
#include "app/new_images.h"
#include "platform/image_decoder.h"

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QUrl>

#include <utility>

namespace de {

namespace {

// The file that the address names, without links in its path. Empty if it may not be read.
QString allowedFile(const QString& folder, std::string_view address) {
    const QString name =
        QUrl::fromPercentEncoding(QByteArray(address.data(), static_cast<qsizetype>(address.size())));
    // A colon is in every address of the web, and on Windows after a drive.
    if (folder.isEmpty() || name.isEmpty() || name.startsWith(QChar('/')) || name.contains(QChar('\\')) ||
        name.contains(QChar(':')) || name.contains(QChar('\0')))
        return {};
    const QString inside = folder.endsWith(QChar('/')) ? folder : folder + QChar('/');
    if (leadsToShare(inside + name)) // before anything asks the share
        return {};
    const QString real = QFileInfo(inside + name).canonicalFilePath();
    return real.startsWith(inside) ? real : QString();
}

} // namespace

PictureLoader picturesBeside(const QString& file, const CancelToken& cancel) {
    const SectionProps page = *newDocument().finalSection;
    const ImageRoom room{
        page.pageWidth.value_or(0) - page.marginLeft.value_or(0) - page.marginRight.value_or(0),
        page.pageHeight.value_or(0) - page.marginTop.value_or(0) - page.marginBottom.value_or(0)};
    return [folder = QDir(QFileInfo(file).absolutePath()).canonicalPath(), room,
            cancel](std::string_view address) -> Result<Image> {
        const QString path = allowedFile(folder, address);
        NewImages read = path.isEmpty() ? NewImages() : readImages({path}, false, cancel);
        if (read.images.empty())
            return Error{ErrorCode::InvalidArgument, "the picture cannot be read", {}};
        fitInto(read.images.front(), room);
        return std::move(read.images.front());
    };
}

} // namespace de
