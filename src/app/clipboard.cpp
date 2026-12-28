#include "app/clipboard.h"

#include "io/rtf/rtf_exporter.h"
#include "io/rtf/rtf_importer.h"

#include <QByteArray>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMimeData>
#include <QPointer>
#include <QStringList>
#include <QUuid>
#include <QVariant>

#include <algorithm>
#include <cstddef>
#include <new>
#include <span>
#include <string>
#include <utility>

#ifdef Q_OS_MACOS
#include <QUtiMimeConverter>
#endif

namespace de {

namespace {

const QString& sliceFormat() {
    static const QString name = QStringLiteral("application/x-editions-slice");
    return name;
}

// Those that programs use on the systems, whichever this one is.
const QStringList& rtfFormats() {
    static const QStringList names{
        QStringLiteral("text/rtf"), QStringLiteral("application/rtf"),
        QStringLiteral("application/x-qt-windows-mime;value=\"Rich Text Format\"")};
    return names;
}

#ifdef Q_OS_MACOS
// Qt itself knows the RTF of macOS as HTML only.
class RtfOfMac : public QObject, private QUtiMimeConverter {
public:
    using QObject::QObject;

private:
    static QString uti() { return QStringLiteral("public.rtf"); }
    QString utiForMime(const QString& mime) const override {
        return mime == rtfFormats().constFirst() ? uti() : QString();
    }
    QString mimeForUti(const QString& name) const override {
        return name == uti() ? rtfFormats().constFirst() : QString();
    }
    QList<QByteArray> convertFromMime(const QString& /*mime*/, const QVariant& data,
                                      const QString& /*uti*/) const override {
        return {data.toByteArray()};
    }
    QVariant convertToMime(const QString& /*mime*/, const QList<QByteArray>& data,
                           const QString& /*uti*/) const override {
        return data.isEmpty() ? QByteArray() : data.constFirst();
    }
};
#endif

// Makes the RTF when it is asked for, as that takes a while for a long text.
class CopiedData : public QMimeData {
public:
    explicit CopiedData(std::shared_ptr<const Slice> slice) : slice_(std::move(slice)) {}

    QStringList formats() const override { return QMimeData::formats() << rtfFormat(); }

protected:
    QVariant retrieveData(const QString& format, QMetaType type) const override {
        if (format != rtfFormat())
            return QMimeData::retrieveData(format, type);
        try {
            return QByteArray::fromStdString(rtfOf(*slice_));
        } catch (const std::bad_alloc&) {
            return {}; // they have the plain text
        }
    }

private:
    std::shared_ptr<const Slice> slice_;
};

struct Copied {
    QByteArray number;
    std::shared_ptr<const Slice> slice;
};
Copied& lastCopied() {
    static Copied result;
    return result;
}

} // namespace

const QString& rtfFormat() {
#ifdef Q_OS_MACOS
    static const QPointer<RtfOfMac> converter = new RtfOfMac(qApp);
#endif
#ifdef Q_OS_WIN
    return rtfFormats().constLast();
#else
    return rtfFormats().constFirst();
#endif
}

bool hasRtf(const QMimeData& data) {
    static_cast<void>(rtfFormat()); // so that Qt knows it
    return std::ranges::any_of(rtfFormats(), [&](const QString& each) { return data.hasFormat(each); });
}

std::optional<Slice> rtfFrom(const QMimeData& data, const Document& target) {
    if (!hasRtf(data))
        return {};
    const auto format =
        std::ranges::find_if(rtfFormats(), [&](const QString& each) { return data.hasFormat(each); });
    const QByteArray bytes = data.data(*format);
    MemorySource source(std::as_bytes(std::span(bytes.constData(), static_cast<std::size_t>(bytes.size()))));
    Result<RtfPiece> result = readRtfSlice(source, target, {});
    if (!result || result.value().slice.isEmpty())
        return {};
    return std::move(result).value().slice;
}

bool copyToClipboard(Slice slice) {
    static const QMetaObject::Connection watching =
        QObject::connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, [] {
            if (!copiedSlice())
                lastCopied() = {};
        });
    const QString text = QString::fromStdU16String(plainText(slice));
    Copied next{QUuid::createUuid().toRfc4122(), std::make_shared<const Slice>(std::move(slice))};
    auto data = std::make_unique<CopiedData>(next.slice);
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
