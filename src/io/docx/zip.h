#pragma once

#include "core/base/result.h"
#include "io/base/byte_stream.h"
#include "io/base/cancel_token.h"
#include "io/base/limits.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace de {

// One file in a ZIP archive, still packed. Copies share the bytes, which it keeps alive: for an archive that
// was read, they are the archive.
struct ZipEntry {
    std::string name;
    std::uint16_t method = 0; // 0 is stored and 8 is deflated; others are kept but cannot be unpacked
    std::uint32_t crc = 0;    // of the unpacked bytes, as the archive claims
    std::uint64_t size = 0;   // unpacked, as the archive claims
    std::shared_ptr<const std::vector<std::byte>> storage;
    std::size_t offset = 0, packedSize = 0; // in the storage

    std::span<const std::byte> packed() const { return std::span(*storage).subspan(offset, packedSize); }
};

// All entries as the directory at the end of the archive lists them, without unpacking anything. Names are
// in UTF-8 unless they lie about it, and not checked. Refuses a damaged directory, more entries than allowed,
// and encryption.
Result<std::vector<ZipEntry>> readZip(std::vector<std::byte> archive, const Limits& limits);

// The unpacked bytes. LimitExceeded as soon as there are more than `most`; otherwise fails if they do not
// match the size and the CRC of the entry, or on a cancellation.
Result<std::vector<std::byte>> unpack(const ZipEntry& entry, std::uint64_t most,
                                      const CancelToken& cancel = {});
// The same without keeping them. `unpacked` is how many there were, also after a failure.
Result<void> checkEntry(const ZipEntry& entry, std::uint64_t most, std::uint64_t& unpacked,
                        const CancelToken& cancel = {});

// That of an entry with these bytes.
std::uint32_t crcOf(std::span<const std::byte> bytes);

// Deflated, or stored if that is not longer.
Result<ZipEntry> pack(std::string name, std::vector<std::byte> bytes, const CancelToken& cancel = {});

// An archive of these entries in this order, packed as they are. Always with the same date, so that the same
// document gives the same file. Fails before it writes anything if they need more than an archive with sizes
// of 32 bits can hold.
Result<void> writeZip(std::span<const ZipEntry> entries, ByteSink& sink, const CancelToken& cancel = {});

} // namespace de
