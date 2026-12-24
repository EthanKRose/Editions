#include "platform/image_decoder.h"

#include "core/base/document_limits.h"
#include "platform/image_parts.h"

#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QImageReader>
#include <QImageWriter>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#if defined(__SANITIZE_ADDRESS__) // GCC
#define DE_FINDS_LEAKS
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define DE_FINDS_LEAKS
#endif
#endif
#ifdef DE_FINDS_LEAKS
#include <sanitizer/lsan_interface.h>
#endif

namespace de {

namespace {

using Bytes = std::span<const std::byte>;

constexpr std::uint64_t mostPixels = DocumentLimits().imagePixels;

struct Format {
    const char* key;  // that Qt has for it
    const char* name; // for the user
    bool (*isIt)(Bytes);
};

constexpr std::size_t bmpHeader = 14, bmpWithResolution = bmpHeader + 40;
bool isBmp(Bytes bytes) { // BM alone begins many a text
    static constexpr std::uint32_t sizes[] = {12, 40, 52, 56, 64, 108, 124};
    return hasAt(bytes, 0, "BM") && bytes.size() >= bmpHeader + 4 &&
           std::ranges::find(sizes, numberAt(bytes, bmpHeader, 4, false)) != std::end(sizes);
}

constexpr Format formats[] = {
    {"png", "PNG", [](Bytes bytes) { return hasAt(bytes, 0, "\x89PNG\r\n\x1A\n"); }},
    {"jpeg", "JPEG", [](Bytes bytes) { return hasAt(bytes, 0, "\xFF\xD8\xFF"); }},
    {"gif", "GIF", [](Bytes bytes) { return hasAt(bytes, 0, "GIF87a") || hasAt(bytes, 0, "GIF89a"); }},
    {"bmp", "BMP", isBmp},
    {"webp", "WebP", [](Bytes bytes) { return hasAt(bytes, 0, "RIFF") && hasAt(bytes, 8, "WEBP"); }},
};

// What the decoder needs of a file, as a file that ends for its reader when a stop is requested.
class Source : public QIODevice {
public:
    Source(Bytes file, std::stop_token stop) : parts_(neededParts(file)), stop_(std::move(stop)) {
        starts_.reserve(parts_.size());
        for (const Bytes& part : parts_) {
            starts_.push_back(size_);
            size_ += static_cast<qint64>(part.size());
        }
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    }
    qint64 size() const override { return size_; }

protected:
    qint64 readData(char* to, qint64 most) override {
        if (stop_.stop_requested())
            return -1;
        const qint64 length = std::max<qint64>(std::min(most, size_ - pos()), 0);
        const auto next = std::ranges::upper_bound(starts_, pos());
        auto part = static_cast<std::size_t>(next - starts_.begin()) - (next == starts_.begin() ? 0 : 1);
        for (qint64 done = 0; done < length; ++part) {
            const Bytes from = parts_[part].subspan(static_cast<std::size_t>(pos() + done - starts_[part]));
            const std::size_t count = std::min(from.size(), static_cast<std::size_t>(length - done));
            std::memcpy(to + done, from.data(), count);
            done += static_cast<qint64>(count);
        }
        return length;
    }
    qint64 writeData(const char* /*from*/, qint64 /*length*/) override { return -1; }

private:
    std::vector<Bytes> parts_;
    std::vector<qint64> starts_; // of the parts in the file that they are together
    qint64 size_ = 0;
    std::stop_token stop_;
};

// The other way round. Refuses more than a picture may have.
class Target : public QIODevice {
public:
    explicit Target(std::stop_token stop) : stop_(std::move(stop)) {
        open(QIODevice::WriteOnly | QIODevice::Unbuffered);
    }
    std::vector<std::byte> bytes;

protected:
    qint64 readData(char* /*to*/, qint64 /*most*/) override { return -1; }
    qint64 writeData(const char* from, qint64 length) override {
        if (stop_.stop_requested() || bytes.size() + static_cast<std::size_t>(length) > mostImageBytes)
            return -1;
        const auto* first = reinterpret_cast<const std::byte*>(from);
        bytes.insert(bytes.end(), first, first + length);
        return length;
    }

private:
    std::stop_token stop_;
};

// Null for all that is none of the five, so that no other decoder is ever asked.
const Format* formatOf(Bytes bytes) {
    const auto* found = std::ranges::find_if(formats, [&](const Format& each) { return each.isIt(bytes); });
    return found == std::end(formats) ? nullptr : found;
}

void prepare(QImageReader& reader) {
    // For headers that say less than the decoder finds. As much as the largest picture takes with 16 bits.
    static const bool isLimited = [] {
        QImageReader::setAllocationLimit(static_cast<int>(mostPixels * 8 / 1'048'576) + 1);
        return true;
    }();
    static_cast<void>(isLimited);
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(true);
}

QSize sizeOf(const QImageReader& reader) {
    QSize size = reader.size();
    if (size.height() < 0 && size.height() > std::numeric_limits<int>::min()) // a BMP from the top down
        size.setHeight(-size.height());
    return size;
}
bool isAllowed(QSize size) {
    return !size.isEmpty() &&
           static_cast<std::uint64_t>(size.width()) * static_cast<std::uint64_t>(size.height()) <= mostPixels;
}
bool isLying(const QImageReader& reader) { // rows are shown as columns
    return reader.transformation().testFlag(QImageIOHandler::TransformationRotate90);
}

// Pixels per inch across and down, as they are stored; 0 if there are none.
std::pair<double, double> storedDpi(Bytes bytes, std::string_view format) {
    constexpr double inch = 0.0254;
    const auto perInch = [&](std::size_t x, std::size_t y, std::size_t length, bool isBig, double unit) {
        return std::pair(std::round(numberAt(bytes, x, length, isBig) * unit),
                         std::round(numberAt(bytes, y, length, isBig) * unit));
    };
    if (format == "png") {
        for (std::size_t at = 8; at + 21 <= bytes.size() && !hasAt(bytes, at + 4, "IDAT");
             at += std::size_t{12} + numberAt(bytes, at, 4, true))
            if (hasAt(bytes, at + 4, "pHYs") && std::to_integer<int>(bytes[at + 16]) == 1)
                return perInch(at + 8, at + 12, 4, true, inch);
    } else if (format == "jpeg") {
        constexpr std::uint32_t startOfScan = 0xFFDA, first = 0xFFC0, last = 0xFFFE;
        for (std::size_t at = 2; at + 16 <= bytes.size();
             at += 2 + std::max<std::size_t>(numberAt(bytes, at + 2, 2, true), 2)) {
            const std::uint32_t marker = numberAt(bytes, at, 2, true);
            if (marker < first || marker > last || marker == startOfScan)
                break;
            const int unit = std::to_integer<int>(bytes[at + 11]);
            if (hasAt(bytes, at + 4, std::string_view("JFIF\0", 5)) && (unit == 1 || unit == 2))
                return perInch(at + 12, at + 14, 2, true, unit == 1 ? 1 : 2.54);
        }
    } else if (format == "bmp" && bytes.size() >= bmpWithResolution &&
               numberAt(bytes, bmpHeader, 4, false) >= 40) {
        return perInch(38, 42, 4, false, inch);
    }
    return {};
}

Error noPicture(const char* message) { return {ErrorCode::InvalidArgument, message, "read a picture"}; }
Error tooLarge(const char* message) { return {ErrorCode::LimitExceeded, message, "read a picture"}; }

} // namespace

Result<ImageInfo> readImageInfo(Bytes bytes) {
    if (bytes.size() > mostImageBytes)
        return tooLarge("the file is too large");
    const Format* format = formatOf(bytes);
    if (!format)
        return noPicture("not a picture of a known format");
    Source source(bytes, {});
    QImageReader reader(&source, format->key);
    prepare(reader);
    QSize size = sizeOf(reader);
    if (size.isEmpty())
        return noPicture("the header is damaged");
    if (!isAllowed(size))
        return tooLarge("the picture has too many pixels");
    auto [x, y] = storedDpi(bytes, format->key);
    if (isLying(reader)) {
        size.transpose();
        std::swap(x, y);
    }
    constexpr double least = 20, most = 5000;
    if (std::min(x, y) < least || std::max(x, y) > most)
        x = y = 96;
    return ImageInfo{static_cast<std::uint32_t>(size.width()), static_cast<std::uint32_t>(size.height()), x,
                     y};
}

QImage decodeImage(Bytes bytes, QSize atMost, const std::stop_token& stop) {
    const Format* format = bytes.size() <= mostImageBytes ? formatOf(bytes) : nullptr;
    if (!format)
        return {};
    Source source(bytes, stop);
    QImageReader reader(&source, format->key);
    prepare(reader);
    const QSize size = sizeOf(reader);
    if (!isAllowed(size))
        return {};
    const QSize wanted =
        (isLying(reader) ? atMost.transposed() : atMost).boundedTo(size).expandedTo(QSize(1, 1));
    if (wanted != size) // it is turned after that
        reader.setScaledSize(wanted);
    QImage result = reader.read();
    if (stop.stop_requested())
        return {};
    const QImage::Format shown =
        result.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32;
    return std::move(result).convertToFormat(shown);
}

std::vector<std::byte> toPng(const QImage& image, const std::stop_token& stop) {
    Target target(stop);
    QImageWriter writer(&target, "png");
    writer.setQuality(75); // which here is the time to pack it: a photo is 20% larger, and ready in a fifth
#ifdef DE_FINDS_LEAKS
    // When a write fails, libpng jumps out of Qt's function (write() in qpnghandler.cpp), which then does not
    // free its list of rows, 8 bytes each. To let it go on instead would make closing wait for the picture.
    const __lsan::ScopedDisabler leakOfQt;
#endif
    if (!writer.write(image))
        return {};
    return std::move(target.bytes);
}

bool leadsToShare(const QString& path) {
    namespace fs = std::filesystem;
    constexpr int mostLinks = 40;
    fs::path whole = path.toStdU16String();
    for (int links = 0; links <= mostLinks; ++links) {
        // As it was written: libstdc++ makes one slash of two in the generic form, and to convert a name that
        // is no Unicode fails.
        const auto& name = whole.native();
        const auto isSlash = [&name](std::size_t i) {
            return i < name.size() && (name[i] == '/' || name[i] == '\\');
        };
        const bool isStored = name.size() > 3 && name[1] == '?' && name[2] == '?' && isSlash(3); // by Windows
        if (isSlash(0) && (isSlash(1) || isStored))
            return true;
#ifdef Q_OS_WIN
        // Qt looks at the target of a shortcut, which can be on a share. It is no picture itself.
        if (QString::fromStdWString(name).endsWith(QLatin1String(".lnk"), Qt::CaseInsensitive))
            return true;
#endif
        // One link at a time, as what is behind it may be on the share.
        fs::path before = whole.root_path(), next;
        for (const fs::path& part : whole.relative_path()) {
            if (!next.empty()) {
                next /= part;
                continue;
            }
            std::error_code error;
            const fs::path target = fs::read_symlink(before / part, error);
            if (error)
                before /= part;
            else
                next = before / target;
        }
        if (next.empty())
            return false;
        whole = next;
    }
    return true;
}

Result<std::vector<std::byte>> readImageFile(const QString& path, const std::stop_token& stop) {
    const QFileInfo info(path);
    if (!info.isFile()) // or a link to one: opening a pipe would wait
        return noPicture("not a file");
    if (info.size() > static_cast<qint64>(mostImageBytes))
        return tooLarge("the file is too large");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
        return noPicture("the file cannot be read");
    try {
        std::vector<std::byte> result(static_cast<std::size_t>(info.size()));
        constexpr qint64 step = 4'194'304;
        for (qint64 done = 0; done < info.size();) {
            const qint64 length = stop.stop_requested()
                                      ? -1
                                      : file.read(reinterpret_cast<char*>(result.data()) + done,
                                                  std::min(step, info.size() - done));
            if (length <= 0)
                return noPicture("the file cannot be read");
            done += length;
        }
        return result;
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "read a picture"};
    }
}

QStringList readableImageFormats() {
    QStringList result;
    for (const Format& each : formats)
        if (QImageReader::supportedImageFormats().contains(each.key))
            result += QLatin1String(each.name);
    return result;
}

} // namespace de
