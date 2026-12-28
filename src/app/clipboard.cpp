#include "app/clipboard.h"

#include "io/rtf/rtf_exporter.h"
#include "io/rtf/rtf_importer.h"

#include <QByteArray>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMimeData>
#include <QStringList>
#include <QUuid>
#include <QVariant>

#include <algorithm>
#include <cstddef>
#include <new>
#include <span>
#include <string>
#include <utility>
#include <vector>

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
// Qt itself knows the RTF of macOS as HTML only. Qt keeps it from its construction on, and deletes it with
// its own ones. So it still lives when the app quits and Qt asks for the content that was only announced.
class RtfOfMac : public QUtiMimeConverter {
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
    [[maybe_unused]] static const auto* const converter = new RtfOfMac;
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

std::optional<RtfPiece> rtfFrom(const QMimeData& data, const Document& target) {
    if (!hasRtf(data))
        return {};
    const auto format =
        std::ranges::find_if(rtfFormats(), [&](const QString& each) { return data.hasFormat(each); });
    const QByteArray bytes = data.data(*format);
    MemorySource source(std::as_bytes(std::span(bytes.constData(), static_cast<std::size_t>(bytes.size()))));
    Limits limits; // the window waits meanwhile
    limits.rtfFile = 128 * Limits::megabyte;
    limits.document.inlines = limits.document.pastedText; // each has a character
    Result<RtfPiece> result = readRtfSlice(source, target, limits);
    if (!result || result.value().slice.isEmpty())
        return {};
    const bool hasLostCharacters = std::ranges::any_of(
        result.value().report.items, [](const LossItem& each) { return each.code == LossCode::Encoding; });
    if (hasLostCharacters && data.hasText())
        return {};
    return std::move(result).value();
}

bool isTooLongToPaste(QStringView text) {
    const DocumentLimits limits;
    std::size_t length = 0, paragraphs = 1;
    char16_t before = 0;
    for (const QChar each : text) {
        const char16_t unit = each.unicode();
        const bool isEnd =
            unit == u'\r' || unit == u'\n' || unit == u'\f' || unit == u'\u0085' || unit == u'\u2029';
        if (isEnd && !(before == u'\r' && unit == u'\n'))
            ++paragraphs;
        length = isEnd ? 0 : length + 1;
        if (length > limits.pastedParagraph)
            return true;
        before = unit;
    }
    return static_cast<std::size_t>(text.size()) > limits.pastedText ||
           paragraphs > limits.pastedParagraphs + 1;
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

QString describe(const DropReport& dropped, const LossReport& read) {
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
    const auto nameOfLost = [](const LossItem& item) {
        const auto tr = [](const char* text) { return QCoreApplication::translate("Clipboard", text); };
        switch (item.code) {
        case LossCode::UnknownElement:
            return tr("content that Editions does not know");
        case LossCode::UnreadablePicture:
            return tr("pictures that cannot be read");
        case LossCode::DamagedPart:
            return tr("the end of the text");
        case LossCode::Encoding:
            return tr("characters in an encoding that Editions does not know");
        default:
            return QString::fromStdU16String(item.detail);
        }
    };
    std::vector<std::pair<QString, std::size_t>> counts; // by name
    const auto add = [&counts](const QString& name, std::size_t count) {
        const auto known = std::ranges::find(counts, name, &std::pair<QString, std::size_t>::first);
        if (known == counts.end())
            counts.emplace_back(name, count);
        else
            known->second += count;
    };
    for (const LossItem& each : read.items)
        if (each.severity == LossSeverity::Lost)
            add(nameOfLost(each), static_cast<std::size_t>(each.count));
    for (const auto& [kind, count] : dropped)
        add(nameOf(kind), count);
    QStringList all;
    for (const auto& [name, count] : counts)
        all += QStringLiteral("%1 (%2)").arg(name).arg(count);
    return all.join(QStringLiteral("; "));
}

} // namespace de
