#include "platform/image_decoder.h"

#include "core/base/document_limits.h"
#include "support/pictures.h"

#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QTransform>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif

using namespace de;
using namespace de::test;

namespace {

constexpr QSize anySize(1'000'000, 1'000'000);

bool isAbout(const QColor& a, const QColor& b) {
    constexpr int most = 24;
    return std::abs(a.red() - b.red()) < most && std::abs(a.green() - b.green()) < most &&
           std::abs(a.blue() - b.blue()) < most;
}
// Whether the picture looks like quarters().
bool showsQuarters(const QImage& image) {
    const int x = image.width() / 4, y = image.height() / 4;
    return isAbout(image.pixelColor(x, y), Qt::red) && isAbout(image.pixelColor(3 * x, y), Qt::green) &&
           isAbout(image.pixelColor(x, 3 * y), Qt::blue) &&
           isAbout(image.pixelColor(3 * x, 3 * y), Qt::yellow);
}

// quarters() as a camera that was held differently stores it, with a note of that (EXIF 2.3, 4.6.4 A).
Bytes turned(int orientation, int width, int height) {
    const bool isLying = orientation >= 5; // rows are columns
    static constexpr bool fromRight[] = {false, true, true, false, false, true, true, false};
    static constexpr bool fromBottom[] = {false, false, true, true, false, false, true, true};
    const QImage upright = quarters(width, height);
    QImage stored(isLying ? height : width, isLying ? width : height, QImage::Format_RGB32);
    for (int y = 0; y < stored.height(); ++y)
        for (int x = 0; x < stored.width(); ++x) {
            const int right = isLying ? y : x, down = isLying ? x : y;
            stored.setPixel(x, y,
                            upright.pixel(fromRight[orientation - 1] ? width - 1 - right : right,
                                          fromBottom[orientation - 1] ? height - 1 - down : down));
        }
    Bytes result = bytesOf(stored, "jpeg");
    const Bytes note =
        bytesOf({0xFF, 0xE1, 0,    34,   'E', 'x', 'i', 'f', 0, 0, 'M', 'M',         0, 42, 0, 0, 0, 8,
                 0,    1,    0x01, 0x12, 0,   3,   0,   0,   0, 1, 0,   orientation, 0, 0,  0, 0, 0, 0});
    result.insert(result.begin() + 2, note.begin(), note.end());
    return result;
}

} // namespace

TEST_CASE("images: the formats that are read", "[images]") {
    for (const char* format : {"png", "jpeg", "gif", "bmp", "webp"}) {
        CAPTURE(format);
        const Bytes bytes =
            std::string_view(format) == "gif" ? animatedGif() : bytesOf(quarters(40, 20), format);
        if (bytes.empty()) {
            CHECK(std::string_view(format) == "webp"); // for which Qt needs a module of its own
            continue;
        }
        const Result<ImageInfo> info = readImageInfo(bytes);
        REQUIRE(info.ok());
        const QImage image = decodeImage(bytes, anySize);
        CHECK(info.value().width == static_cast<std::uint32_t>(image.width()));
        CHECK(info.value().height == static_cast<std::uint32_t>(image.height()));
        if (std::string_view(format) == "gif")
            CHECK(image.pixelColor(0, 0) == QColor(Qt::red)); // the first picture of two
        else
            CHECK((image.size() == QSize(40, 20) && showsQuarters(image)));
    }
    CHECK(readableImageFormats().size() >= 4);
}

TEST_CASE("images: anything else is no image, whatever Qt could read", "[images]") {
    const std::vector<std::pair<const char*, Bytes>> others{
        {"nothing", {}},
        {"SVG", bytesOf(R"(<svg xmlns="http://www.w3.org/2000/svg" width="9" height="9"/>)")},
        {"TIFF", bytesOf({'I', 'I', 42, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0})},
        {"TIFF of the other kind", bytesOf({'M', 'M', 0, 42, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0})},
        {"icon", bytesOf(quarters(16, 16), "ico")},
        {"PDF", bytesOf("%PDF-1.7\n")},
        {"portable pixmap", bytesOf(quarters(4, 4), "ppm")},
        {"text that begins like a BMP", bytesOf("BMW is a maker of cars, and this is only a text about it.")},
        {"RIFF that is a sound", bytesOf("RIFF\x24\x08\x01\x01WAVEfmt ")},
    };
    for (const auto& [name, bytes] : others) {
        CAPTURE(name);
        CHECK_FALSE(readImageInfo(bytes).ok());
        CHECK(decodeImage(bytes, anySize).isNull());
    }
}

TEST_CASE("images: what is damaged or cut off", "[images]") {
    for (const char* format : {"png", "jpeg", "bmp"}) {
        CAPTURE(format);
        const Bytes whole = bytesOf(quarters(64, 64), format);
        for (std::size_t length = 0; length < whole.size(); length += 1 + whole.size() / 40) {
            const Bytes cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(length));
            const QImage image = decodeImage(cut, anySize); // the upper part, or nothing
            CHECK((image.isNull() || image.size() == QSize(64, 64)));
            CHECK((image.isNull() || readImageInfo(cut).ok()));
        }
        CHECK_FALSE(readImageInfo({whole.data(), 12}).ok());
    }
    Bytes png = bytesOf(quarters(64, 64), "png");
    png.resize(png.size() / 2);
    CHECK(readImageInfo(png).ok());
    CHECK(decodeImage(png, anySize).isNull());
}

TEST_CASE("images: too many pixels are never decoded", "[images]") {
    const Bytes small = bytesOf(quarters(4, 4), "png");
    const Result<ImageInfo> huge = readImageInfo(claiming(small, 100'000, 100'000));
    REQUIRE_FALSE(huge.ok());
    CHECK(huge.error().code == ErrorCode::LimitExceeded);
    CHECK(decodeImage(claiming(small, 100'000, 100'000), {10, 10}).isNull());
    CHECK(readImageInfo(claiming(small, 10'000, 10'000)).ok());
    CHECK_FALSE(readImageInfo(claiming(small, 10'000, 10'001)).ok());
    CHECK_FALSE(readImageInfo(claiming(small, 0, 10)).ok());
    CHECK_FALSE(readImageInfo(claiming(small, 0x7FFFFFFF, 0x7FFFFFFF)).ok());

    // The screen of the GIF is a pixel, or nothing, and the picture in it has 65,535 times as many.
    for (const int screen : {0, 1}) {
        Bytes gif = animatedGif();
        gif[6] = gif[8] = static_cast<std::byte>(screen);
        for (const std::size_t at : {24U, 25U, 26U, 27U})
            gif[at] = std::byte{0xFF};
        const QImage image = decodeImage(gif, anySize);
        CHECK(static_cast<std::uint64_t>(image.width()) * static_cast<std::uint64_t>(image.height()) <=
              DocumentLimits().imagePixels);
    }
}

TEST_CASE("images: more bytes than a part may have are not looked at", "[images]") {
    // Only the count is wrong: nothing behind the small picture is ever read.
    const Bytes small = bytesOf(quarters(4, 4), "png");
    const Result<ImageInfo> info = readImageInfo({small.data(), mostImageBytes + 1});
    REQUIRE_FALSE(info.ok());
    CHECK(info.error().code == ErrorCode::LimitExceeded);
    CHECK(decodeImage({small.data(), mostImageBytes + 1}, anySize).isNull());
}

TEST_CASE("images: as large as needed, and never larger than they are", "[images]") {
    for (const char* format : {"png", "jpeg", "bmp"}) {
        CAPTURE(format);
        const Bytes bytes = bytesOf(quarters(400, 200), format);
        const QImage half = decodeImage(bytes, {100, 50});
        CHECK((half.size() == QSize(100, 50) && showsQuarters(half)));
        CHECK(decodeImage(bytes, {4000, 100}).size() == QSize(400, 100));
        CHECK(decodeImage(bytes, {0, 0}).size() == QSize(1, 1));
    }
    CHECK(decodeImage(bytesOf(quarters(1, 1), "png"), {500, 500}).size() == QSize(1, 1));
}

TEST_CASE("images: a BMP can begin with its upper row", "[images]") {
    const QImage picture = quarters(40, 20);
    Bytes bytes = bytesOf(picture.transformed(QTransform().scale(1, -1)), "bmp");
    REQUIRE(bytes.at(22) == std::byte{20});
    bytes[22] = std::byte{0xEC}; // the height is -20 now
    bytes[23] = bytes[24] = bytes[25] = std::byte{0xFF};
    const Result<ImageInfo> info = readImageInfo(bytes);
    REQUIRE(info.ok());
    CHECK((info.value().width == 40 && info.value().height == 20));
    CHECK(decodeImage(bytes, anySize) == picture);
    CHECK(showsQuarters(decodeImage(bytes, {20, 10})));
    bytes[22] = bytes[23] = bytes[24] = std::byte{0}; // the least number there is
    bytes[25] = std::byte{0x80};
    CHECK_FALSE(readImageInfo(bytes).ok());
    CHECK(decodeImage(bytes, anySize).isNull());
}

TEST_CASE("images: a camera can have been held in eight ways", "[images]") {
    for (int orientation = 1; orientation <= 8; ++orientation) {
        CAPTURE(orientation);
        const Bytes bytes = turned(orientation, 160, 80);
        const Result<ImageInfo> info = readImageInfo(bytes);
        REQUIRE(info.ok());
        CHECK((info.value().width == 160 && info.value().height == 80));
        const QImage whole = decodeImage(bytes, anySize), smaller = decodeImage(bytes, {60, 40});
        CHECK((whole.size() == QSize(160, 80) && showsQuarters(whole)));
        CHECK((smaller.size() == QSize(60, 40) && showsQuarters(smaller)));
    }
}

TEST_CASE("images: transparency, 16 bits and CMYK", "[images]") {
    QImage glass(20, 20, QImage::Format_ARGB32);
    glass.fill(QColor(255, 0, 0, 128));
    CHECK(std::abs(decodeImage(bytesOf(glass, "png"), anySize).pixelColor(5, 5).alpha() - 128) < 3);

    const QImage deep = decodeImage(bytesOf(quarters(40, 20, QImage::Format_RGBA64), "png"), anySize);
    CHECK(showsQuarters(deep));
    CHECK(deep.depth() == 32);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    const Bytes print = bytesOf(quarters(40, 20).convertToFormat(QImage::Format_CMYK8888), "jpeg");
    REQUIRE(!print.empty());
    const QImage shown = decodeImage(print, anySize);
    CHECK(showsQuarters(shown));
    CHECK(shown.format() != QImage::Format_CMYK8888);
#endif
}

TEST_CASE("images: the resolution, if it is one", "[images]") {
    const auto dpiOf = [](int perMeterX, int perMeterY, const char* format) {
        QImage image = quarters(40, 20);
        image.setDotsPerMeterX(perMeterX);
        image.setDotsPerMeterY(perMeterY);
        const Result<ImageInfo> info = readImageInfo(bytesOf(image, format));
        return info.ok() ? std::pair(info.value().dpiX, info.value().dpiY) : std::pair(0.0, 0.0);
    };
    for (const char* format : {"png", "jpeg", "bmp"}) {
        CAPTURE(format);
        CHECK(dpiOf(5669, 11811, format) == std::pair(144.0, 300.0));
        CHECK(dpiOf(40, 40, format) == std::pair(96.0, 96.0));          // 1 dpi
        CHECK(dpiOf(5669, 2'000'000, format) == std::pair(96.0, 96.0)); // one that is absurd spoils both
    }
    CHECK(readImageInfo(animatedGif()).value().dpiX == 96);
    // The camera was held upright, so what the file calls across is down.
    Bytes lying = turned(6, 40, 20);
    const Bytes jfif = bytesOf({0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 1, 0, 100, 0, 200, 0, 0});
    lying.insert(lying.begin() + 2, jfif.begin(), jfif.end());
    const Result<ImageInfo> info = readImageInfo(lying);
    REQUIRE(info.ok());
    CHECK((info.value().dpiX == 200 && info.value().dpiY == 100));
}

TEST_CASE("images: decoding can be stopped", "[images]") {
    std::stop_source stop;
    const Bytes bytes = bytesOf(quarters(400, 400), "png");
    CHECK_FALSE(decodeImage(bytes, anySize, stop.get_token()).isNull());
    stop.request_stop();
    CHECK(decodeImage(bytes, anySize, stop.get_token()).isNull());
    CHECK(toPng(quarters(400, 400), stop.get_token()).empty());
}

TEST_CASE("images: a picture without a file becomes a PNG", "[images]") {
    QImage screenshot = quarters(300, 200);
    screenshot.setDotsPerMeterX(5669);
    screenshot.setDotsPerMeterY(5669);
    const Bytes png = toPng(screenshot);
    CHECK(decodeImage(png, anySize).convertToFormat(QImage::Format_RGB32) == quarters(300, 200));
    CHECK(readImageInfo(png).value().dpiX == 144);
    CHECK(toPng(QImage()).empty());
}

TEST_CASE("images: a link to a network share is known without going there", "[images]") {
    const QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const auto path = [&](const char* name) { return directory.filePath(QLatin1String(name)); };
    const auto link = [&](const char* target, const char* name) {
        std::error_code error;
        std::filesystem::create_symlink(target, path(name).toStdU16String(), error);
        return !error; // Windows allows it to few
    };
    CHECK(leadsToShare("//server/share/a.png"));
    CHECK_FALSE(leadsToShare(path("missing.png")));
    CHECK_FALSE(leadsToShare({}));
    if (!link("//server/share/a.png", "a.png"))
        return;
    CHECK(leadsToShare(path("a.png")));
    REQUIRE((link("a.png", "b.png") && link("//server/share", "folder") && link("missing.png", "c.png") &&
             link("loop.png", "loop.png")));
    CHECK(leadsToShare(path("b.png")));
    CHECK(leadsToShare(path("folder/a.png")));
    CHECK_FALSE(leadsToShare(path("c.png")));
    CHECK(leadsToShare(path("loop.png"))); // or anywhere
    if (link("\xFF/a.png", "odd.png"))     // no text in Unicode
        CHECK_FALSE(leadsToShare(path("odd.png")));
}

TEST_CASE("images: only regular files of a sane size are read", "[images]") {
    const QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const auto path = [&](const char* name) { return directory.filePath(QLatin1String(name)); };
    const Bytes bytes = bytesOf(quarters(4, 4), "png");
    {
        QFile file(path("picture.txt")); // the name says nothing
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
    }
    const Result<std::vector<std::byte>> read = readImageFile(path("picture.txt"));
    REQUIRE(read.ok());
    CHECK(read.value() == bytes);
    CHECK_FALSE(readImageFile(path("missing.png")).ok());
    CHECK_FALSE(readImageFile(directory.path()).ok());
    CHECK_FALSE(readImageFile({}).ok());
    {
        QFile file(path("large.png")); // only a length: nothing is written
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.resize(static_cast<qint64>(mostImageBytes) + 1));
    }
    const Result<std::vector<std::byte>> large = readImageFile(path("large.png"));
    REQUIRE_FALSE(large.ok());
    CHECK(large.error().code == ErrorCode::LimitExceeded);
#ifndef Q_OS_WIN
    REQUIRE(mkfifo(QFile::encodeName(path("pipe.png")).constData(), 0600) == 0);
    CHECK_FALSE(readImageFile(path("pipe.png")).ok()); // and does not wait for somebody to write
    CHECK_FALSE(readImageFile(QStringLiteral("/dev/zero")).ok());
#endif
}
