#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Builds ZIP archives for tests, with whatever lie or damage a test needs. It shares no code with src/io.

struct RawEntry {
    std::string name;
    std::string packed; // the bytes in the archive
    std::uint16_t method = 0, flags = 0;
    std::optional<std::uint32_t> crc{};  // default: of `packed`
    std::optional<std::uint64_t> size{}; // default: of `packed`
    bool isZip64 = false;                // sizes and offset in the extra field
    bool isStreamed = false;             // the local header has no sizes; they follow the data
    std::optional<std::uint64_t> packedSize{}, offset{};
};

inline std::uint32_t crcOf(std::string_view bytes) {
    std::uint32_t crc = 0xFFFFFFFF;
    for (const char byte : bytes) {
        crc ^= static_cast<unsigned char>(byte);
        for (int bit = 0; bit < 8; ++bit)
            crc = crc >> 1U ^ (crc % 2 == 1 ? 0xEDB88320U : 0U);
    }
    return ~crc;
}

inline std::string littleEndian(std::uint64_t value, int length) {
    std::string bytes;
    for (int i = 0; i < length; ++i)
        bytes += static_cast<char>(static_cast<unsigned char>(value >> (8U * static_cast<unsigned>(i))));
    return bytes;
}

inline std::string zipOf(const std::vector<RawEntry>& entries) {
    std::string archive, directory;
    for (const RawEntry& entry : entries) {
        const std::uint64_t offset = entry.offset.value_or(archive.size());
        const std::uint64_t packedSize = entry.packedSize.value_or(entry.packed.size());
        const std::uint64_t size = entry.size.value_or(entry.packed.size());
        const auto sizes = [&](bool isKnown) {
            return littleEndian(isKnown ? entry.crc.value_or(crcOf(entry.packed)) : 0, 4) +
                   littleEndian(!isKnown        ? 0
                                : entry.isZip64 ? 0xFFFFFFFF
                                                : packedSize,
                                4) +
                   littleEndian(!isKnown        ? 0
                                : entry.isZip64 ? 0xFFFFFFFF
                                                : size,
                                4);
        };
        const std::string about = littleEndian(entry.flags | (entry.isStreamed ? 8U : 0U), 2) +
                                  littleEndian(entry.method, 2) + littleEndian(0x00210000, 4);
        const std::string extra = entry.isZip64
                                      ? littleEndian(1, 2) + littleEndian(24, 2) + littleEndian(size, 8) +
                                            littleEndian(packedSize, 8) + littleEndian(offset, 8)
                                      : "";
        archive += "PK\x03\x04" + littleEndian(20, 2) + about + sizes(!entry.isStreamed) +
                   littleEndian(entry.name.size(), 2) + littleEndian(0, 2);
        archive += entry.name;
        archive += entry.packed;
        if (entry.isStreamed)
            archive += "PK\x07\x08" + sizes(true);
        directory += "PK\x01\x02" + littleEndian(20, 2) + littleEndian(20, 2) + about + sizes(true);
        directory += littleEndian(entry.name.size(), 2) + littleEndian(extra.size(), 2);
        directory += std::string(10, '\0') + littleEndian(entry.isZip64 ? 0xFFFFFFFF : offset, 4);
        directory += entry.name;
        directory += extra;
    }
    const std::size_t start = archive.size();
    archive += directory;
    return archive + "PK\x05\x06" + littleEndian(0, 4) + littleEndian(entries.size(), 2) +
           littleEndian(entries.size(), 2) + littleEndian(directory.size(), 4) + littleEndian(start, 4) +
           littleEndian(0, 2);
}
