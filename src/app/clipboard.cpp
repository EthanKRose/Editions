#include "app/clipboard.h"

#include <QByteArray>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMimeData>
#include <QStringList>
#include <QUuid>

#include <utility>

namespace de {

namespace {

const QString& sliceFormat() {
    static const QString name = QStringLiteral("application/x-editions-slice");
    return name;
}

struct Copied {
    QByteArray number;
    std::shared_ptr<const Slice> slice;
};
Copied& lastCopied() {
    static Copied result;
    return result;
}

} // namespace

bool copyToClipboard(Slice slice) {
    static const QMetaObject::Connection watching =
        QObject::connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, [] {
            if (!copiedSlice())
                lastCopied() = {};
        });
    const QString text = QString::fromStdU16String(plainText(slice));
    Copied next{QUuid::createUuid().toRfc4122(), std::make_shared<const Slice>(std::move(slice))};
    auto data = std::make_unique<QMimeData>();
    data->setData(sliceFormat(), next.number);
    if (!text.isEmpty())
        data->setText(text);
    const Copied before = std::exchange(lastCopied(), std::move(next));
    QGuiApplication::clipboard()->setMimeData(data.release());
    if (copiedSlice())
        return true;
    lastCopied() = before; // that may still be there
    if (!copiedSlice())
        lastCopied() = {};
    return false;
}

std::shared_ptr<const Slice> copiedSlice() {
    const Copied& last = lastCopied();
    const QMimeData* data = last.slice ? QGuiApplication::clipboard()->mimeData() : nullptr;
    const bool isOurs = data && data->hasFormat(sliceFormat()) && data->data(sliceFormat()) == last.number;
    return isOurs ? last.slice : nullptr;
}

QString describe(const DropReport& dropped) {
    const auto nameOf = [](Dropped kind) {
        const auto tr = [](const char* text) { return QCoreApplication::translate("Clipboard", text); };
        switch (kind) {
        case Dropped::OpaqueContent:
            return tr("content that Editions does not know");
        case Dropped::ContentControl:
            return tr("content controls, but not what is in them");
        case Dropped::ImageDetails:
            return tr("effects of pictures");
        case Dropped::Note:
            return tr("notes");
        case Dropped::Comment:
            return tr("comments");
        case Dropped::Bookmark:
            return tr("bookmarks");
        case Dropped::Field:
            return tr("fields, but not their text");
        case Dropped::SectionBreak:
            return tr("section breaks");
        case Dropped::HeadersAndFooters:
            return tr("headers and footers");
        case Dropped::EmptyTable:
            return tr("empty tables");
        case Dropped::UnknownFormatting:
            return tr("formatting that Editions does not know");
        }
        return QString();
    };
    QStringList all;
    for (const auto& [kind, count] : dropped)
        all += QStringLiteral("%1 (%2)").arg(nameOf(kind)).arg(count);
    return all.join(QStringLiteral("; "));
}

} // namespace de
