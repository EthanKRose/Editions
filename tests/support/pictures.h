#pragma once

#include "core/model/inline.h"

#include <QBuffer>
#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QImageWriter>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

// Pictures as files in memory, made here and never downloaded.
namespace de::test {

using Bytes = std::vector<std::byte>;

inline Bytes bytesOf(const QByteArray& data) {
    const auto* first = reinterpret_cast<const std::byte*>(data.constData());
    return {first, first + data.size()};
}
inline Bytes bytesOf(const char* text) { return bytesOf(QByteArray(text)); }
inline Bytes bytesOf(std::initializer_list<int> values) {
    Bytes result;
    for (const int each : values)
        result.push_back(static_cast<std::byte>(each));
    return result;
}
// Empty if Qt cannot write it.
inline Bytes bytesOf(const QImage& image, const char* format) {
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, format);
    writer.setQuality(95);
    writer.write(image);
    buffer.close();
    return bytesOf(data);
}

// Red, green, blue and yellow quarters, from the top left one on.
inline QImage quarters(int width, int height, QImage::Format format = QImage::Format_RGB32) {
    QImage result(width, height, format);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const bool isRight = 2 * x >= width, isLower = 2 * y >= height;
            result.setPixelColor(x, y,
                                 isLower ? QColor(isRight ? Qt::yellow : Qt::blue)
                                         : QColor(isRight ? Qt::green : Qt::red));
        }
    return result;
}

inline std::uint32_t crcOf(const Bytes& bytes, std::size_t from, std::size_t to) {
    std::uint32_t crc = 0xFFFFFFFF;
    for (std::size_t i = from; i < to; ++i) {
        crc ^= std::to_integer<std::uint32_t>(bytes[i]);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xEDB88320U : 0U);
    }
    return ~crc;
}
inline void putBig(Bytes& bytes, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i)
        bytes[at + i] = static_cast<std::byte>(value >> (24 - 8 * i));
}
// The PNG with another size in its header, whose checksum is right.
inline Bytes claiming(Bytes png, std::uint32_t width, std::uint32_t height) {
    putBig(png, 16, width);
    putBig(png, 20, height);
    putBig(png, 29, crcOf(png, 12, 29));
    return png;
}

// A GIF of one red pixel, then a blue one.
inline Bytes animatedGif() {
    return bytesOf({'G',  'I', 'F', '8', '9', 'a',  1, 0, 1, 0, 0x80, 0, 0, // the screen
                    0xFF, 0,   0,   0,   0,   0xFF,                         // two colors
                    0x2C, 0,   0,   0,   0,   1,    0, 1, 0, 0, 2,    2, 0x44, 1, 0, 0x21,
                    0xF9, 4,   0,   1,   0,   0,    0, // then the next picture
                    0x2C, 0,   0,   0,   0,   1,    0, 1, 0, 0, 2,    2, 0x4C, 1, 0, 0x3B});
}

// A picture for a document, as large as its pixels at 72 dpi.
inline Image imageOf(Bytes bytes, int width, int height) {
    Image result;
    result.blob = Blob(std::move(bytes));
    result.pixelWidth = static_cast<std::uint32_t>(width);
    result.pixelHeight = static_cast<std::uint32_t>(height);
    result.width = width * emuPerPoint;
    result.height = height * emuPerPoint;
    return result;
}
inline Image imageOf(const QImage& image, const char* format = "png") {
    return imageOf(bytesOf(image, format), image.width(), image.height());
}

} // namespace de::test
