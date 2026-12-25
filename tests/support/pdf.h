#pragma once

#include <QByteArray>
#include <QList>
#include <QRegularExpression>
#include <QSizeF>
#include <QString>

#include <cstddef>
#include <map>
#include <span>
#include <vector>

// Reads PDF files as Qt writes them: every object by itself, streams packed with Flate. No reader for others.
namespace de::test {

struct PdfPicture {
    int width = 0, height = 0;
    QByteArray filter;
    QByteArray samples; // three bytes for each pixel if the filter is FlateDecode
};

class PdfFile {
public:
    explicit PdfFile(std::span<const std::byte> bytes)
        : all_(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())) {
        static const QRegularExpression begin(QStringLiteral("(?:^|\\n)(\\d+) 0 obj\\n"));
        const QString text = QString::fromLatin1(all_);
        for (qsizetype at = 0;;) {
            const QRegularExpressionMatch found = begin.match(text, at);
            if (!found.hasMatch())
                break;
            const qsizetype from = found.capturedEnd();
            qsizetype end = all_.indexOf("endobj", from);
            // Packed data can have any bytes, so go by the length, which can be an object behind it.
            const qsizetype stream = all_.indexOf("stream\n", from);
            if (stream >= 0 && stream < end)
                end = all_.indexOf("endobj", all_.indexOf("\nendstream\n", stream));
            if (end < 0)
                break;
            objects_[found.captured(1).toInt()] = all_.mid(from, end - from);
            at = end;
        }
        for (const auto& [number, object] : objects_)
            if (object.contains("/Type /Pages"))
                for (const int kid : numbersIn(between(object, "/Kids", "]")))
                    pages_.push_back(kid);
    }

    bool isWhole() const { return all_.startsWith("%PDF-") && all_.trimmed().endsWith("%%EOF"); }
    const QByteArray& bytes() const { return all_; }
    std::size_t pageCount() const { return pages_.size(); }

    // In points.
    QSizeF sizeOf(std::size_t page) const {
        const QList<QByteArray> numbers =
            between(objects_.at(pages_.at(page)), "/MediaBox [", "]").simplified().split(' ');
        return {numbers.at(2).toDouble(), numbers.at(3).toDouble()};
    }
    // The commands that draw the page.
    QByteArray contentOf(std::size_t page) const {
        return unpacked(numbersIn(between(objects_.at(pages_.at(page)), "/Contents", "\n")).at(0));
    }
    // The text in the order in which it is drawn, by the table of letters of each font.
    QString textOf(std::size_t page) const {
        const QByteArray& object = objects_.at(pages_.at(page));
        QByteArray resources = object;
        if (const QByteArray named = between(object, "/Resources", "\n"); !named.contains("<<"))
            resources = objects_.at(numbersIn(named).at(0));
        std::map<QString, std::map<int, QString>> fonts;
        static const QRegularExpression fontName(QStringLiteral("/(F\\d+) (\\d+) 0 R"));
        for (auto each = fontName.globalMatch(QString::fromLatin1(resources)); each.hasNext();) {
            const QRegularExpressionMatch font = each.next();
            fonts[font.captured(1)] = lettersOf(font.captured(2).toInt());
        }
        QString result, current;
        static const QRegularExpression command(QStringLiteral("/(F\\d+) |<([0-9a-fA-F]+)>"));
        for (auto each = command.globalMatch(QString::fromLatin1(contentOf(page))); each.hasNext();) {
            const QRegularExpressionMatch found = each.next();
            if (found.hasCaptured(1))
                current = found.captured(1);
            for (qsizetype i = 0; i + 4 <= found.captured(2).size(); i += 4)
                result += fonts[current][found.captured(2).mid(i, 4).toInt(nullptr, 16)];
        }
        return result;
    }
    // Without the masks of transparent ones.
    std::vector<PdfPicture> pictures() const {
        std::vector<PdfPicture> result;
        for (const auto& [number, object] : objects_) {
            if (!object.contains("/Subtype /Image") || object.contains("/DeviceGray"))
                continue;
            const QByteArray filter = between(object, "/Filter /", "\n").trimmed();
            result.push_back({between(object, "/Width ", "\n").toInt(),
                              between(object, "/Height ", "\n").toInt(), filter,
                              filter == "FlateDecode" ? unpacked(number) : QByteArray()});
        }
        return result;
    }
    // The packed programs of fonts that are in the file.
    std::vector<QByteArray> fonts() const {
        std::vector<QByteArray> result;
        for (const auto& [number, object] : objects_)
            if (object.contains("/FontFile"))
                result.push_back(objects_.at(numbersIn(object.mid(object.indexOf("/FontFile") + 10)).at(0)));
        return result;
    }

private:
    static QByteArray between(const QByteArray& text, const char* from, const char* to) {
        const qsizetype at = text.indexOf(from);
        if (at < 0)
            return {};
        const qsizetype begin = at + QByteArray(from).size();
        return text.mid(begin, text.indexOf(to, begin) - begin);
    }
    static std::vector<int> numbersIn(const QByteArray& references) {
        std::vector<int> result;
        static const QRegularExpression reference(QStringLiteral("(\\d+) 0 R"));
        for (auto each = reference.globalMatch(QString::fromLatin1(references)); each.hasNext();)
            result.push_back(each.next().captured(1).toInt());
        return result;
    }
    QByteArray unpacked(int number) const {
        const QByteArray& object = objects_.at(number);
        QByteArray stream = between(object, "stream\n", "\nendstream");
        if (!object.contains("/FlateDecode"))
            return stream;
        return qUncompress(QByteArray("\x10\0\0\0", 4) + stream); // the size is only a guess
    }
    std::map<int, QString> lettersOf(int font) const {
        std::map<int, QString> result;
        const std::vector<int> table = numbersIn(between(objects_.at(font) + '\n', "/ToUnicode", "\n"));
        if (table.empty())
            return result;
        const auto added = [](const QString& hex, int more) {
            QString letters;
            for (qsizetype i = 0; i + 4 <= hex.size(); i += 4)
                letters += QChar(hex.mid(i, 4).toInt(nullptr, 16));
            if (!letters.isEmpty())
                letters.back() = QChar(letters.back().unicode() + more);
            return letters;
        };
        static const QRegularExpression range(
            QStringLiteral("<(\\w{4})>\\s*<(\\w{4})>\\s*(?:<(\\w+)>|\\[([^\\]]*)\\])"));
        for (auto each = range.globalMatch(QString::fromLatin1(unpacked(table.front()))); each.hasNext();) {
            const QRegularExpressionMatch found = each.next();
            const int first = found.captured(1).toInt(nullptr, 16);
            const int last = found.captured(2).toInt(nullptr, 16);
            const QStringList listed = found.captured(4).split(u'>', Qt::SkipEmptyParts);
            for (int i = first; i <= last; ++i)
                result[i] = !found.captured(3).isEmpty()
                                ? added(found.captured(3), i - first)
                                : added(listed.value(i - first).remove(u'<').trimmed(), 0);
        }
        return result;
    }

    QByteArray all_;
    std::map<int, QByteArray> objects_;
    std::vector<int> pages_;
};

} // namespace de::test
