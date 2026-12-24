#include "io/docx/zip.h"

#include <miniz.h>

#include <algorithm>
#include <array>
#include <limits>
#include <new>
#include <optional>
#include <utility>

namespace de {

namespace {

// The largest size that an archive with 32 bits can say. One more means that the size is elsewhere.
constexpr std::uint64_t most32 = std::numeric_limits<std::uint32_t>::max() - 1;
constexpr std::uint16_t stored = 0, deflated = 8;
constexpr std::size_t pieceSize = std::size_t{64} * 1024;

Error damagedFile() { return {ErrorCode::InvalidArgument, "the file is damaged or not complete", {}}; }

const mz_uint8* pointerTo(std::span<const std::byte> bytes) {
    return reinterpret_cast<const mz_uint8*>(bytes.data()); // both are bytes; miniz is C
}

std::uint32_t crcAfter(std::uint32_t crc, std::span<const std::byte> bytes) {
    return bytes.empty() ? crc : static_cast<std::uint32_t>(mz_crc32(crc, pointerTo(bytes), bytes.size()));
}

void append(std::vector<std::byte>& bytes, std::span<const std::byte> more) {
    const std::size_t old = bytes.size();
    bytes.resize(old + more.size()); // GCC 13 warns falsely about an insert at the end
    std::ranges::copy(more, bytes.begin() + static_cast<std::ptrdiff_t>(old));
}

// The directory of an archive in memory, as miniz reads it.
class Directory {
public:
    explicit Directory(std::span<const std::byte> archive) : archive_(archive) {
        zip_.m_pRead = read;
        zip_.m_pIO_opaque = this;
        isOpen_ = mz_zip_reader_init(&zip_, archive.size(), MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY) != 0;
    }
    ~Directory() {
        if (isOpen_)
            mz_zip_reader_end(&zip_);
    }
    Directory(const Directory&) = delete;
    Directory(Directory&&) = delete;
    Directory& operator=(const Directory&) = delete;
    Directory& operator=(Directory&&) = delete;

    bool isOpen() const { return isOpen_; }
    mz_zip_error error() { return mz_zip_get_last_error(&zip_); }
    mz_uint size() { return mz_zip_reader_get_num_files(&zip_); }
    bool describe(mz_uint index, mz_zip_archive_file_stat& about) {
        return mz_zip_reader_file_stat(&zip_, index, &about) != 0;
    }
    std::string name(mz_uint index) {
        std::string name(mz_zip_reader_get_filename(&zip_, index, nullptr, 0),
                         '\0'); // counts a zero at the end
        mz_zip_reader_get_filename(&zip_, index, name.data(), static_cast<mz_uint>(name.size()));
        name.resize(name.empty() ? 0 : name.size() - 1);
        return name;
    }

private:
    // miniz can read from memory itself, but computes pointers outside of it if the archive is damaged.
    static std::size_t read(void* directory, mz_uint64 offset, void* into, std::size_t length) {
        const auto archive = static_cast<const Directory*>(directory)->archive_;
        if (offset > archive.size() || length > archive.size() - offset)
            return 0;
        std::ranges::copy(archive.subspan(static_cast<std::size_t>(offset), length),
                          static_cast<std::byte*>(into));
        return length;
    }

    std::span<const std::byte> archive_;
    mz_zip_archive zip_{};
    bool isOpen_ = false;
};

// Where the packed bytes begin, which only the header in front of them tells. Empty if they or the header
// are not all in the archive.
std::optional<std::size_t> dataOffset(std::span<const std::byte> archive, std::uint64_t header,
                                      std::uint64_t packedSize) {
    constexpr std::size_t headerSize = 30;
    if (header > archive.size() || archive.size() - header < headerSize)
        return {};
    const auto bytes = archive.subspan(static_cast<std::size_t>(header));
    const auto number = [&](std::size_t at) {
        return std::to_integer<std::size_t>(bytes[at]) | std::to_integer<std::size_t>(bytes[at + 1]) << 8U;
    };
    const std::size_t begin = headerSize + number(26) + number(28); // the name and the extra field
    if (number(0) != 0x4B50 || number(2) != 0x0403 || begin > bytes.size() ||
        packedSize > bytes.size() - begin)
        return {};
    return static_cast<std::size_t>(header) + begin;
}

// Hands the unpacked bytes to `take` in pieces, and checks them.
template <class Take>
Result<void> unpackTo(const ZipEntry& entry, std::uint64_t most, std::uint64_t& unpacked,
                      const CancelToken& cancel, Take take) {
    std::uint32_t crc = MZ_CRC32_INIT;
    unpacked = 0;
    const auto accept = [&](std::span<const std::byte> piece) {
        unpacked += piece.size();
        if (unpacked > most)
            return false;
        crc = crcAfter(crc, piece);
        take(piece);
        return true;
    };

    std::span<const std::byte> packed = entry.packed();
    if (entry.method == stored) {
        while (!packed.empty()) {
            if (cancel.stop_requested())
                return cancelledError();
            const auto piece = packed.first(std::min(pieceSize, packed.size()));
            if (!accept(piece))
                return tooLarge(entry.name, most);
            packed = packed.subspan(piece.size());
        }
    } else if (entry.method == deflated) {
        tinfl_decompressor inflator{};
        tinfl_init(&inflator);
        std::vector<std::byte> window(TINFL_LZ_DICT_SIZE); // the last bytes, to which the packed ones refer
        std::size_t at = 0;
        for (tinfl_status status = TINFL_STATUS_HAS_MORE_OUTPUT; status != TINFL_STATUS_DONE;) {
            if (cancel.stop_requested())
                return cancelledError();
            std::size_t inLength = packed.size(), outLength = window.size() - at;
            auto* const out = reinterpret_cast<mz_uint8*>(window.data());
            status = tinfl_decompress(&inflator, pointerTo(packed), &inLength, out, out + at, &outLength, 0);
            packed = packed.subspan(inLength);
            if (!accept(std::span(window).subspan(at, outLength)))
                return tooLarge(entry.name, most);
            at = (at + outLength) % window.size();
            // All the input is there from the beginning, so a wish for more is an error too.
            if (status != TINFL_STATUS_DONE && status != TINFL_STATUS_HAS_MORE_OUTPUT)
                return damagedFile();
        }
    } else {
        return damagedFile();
    }
    if (cancel.stop_requested()) // also for an entry without content
        return cancelledError();
    if (unpacked != entry.size || crc != entry.crc)
        return damagedFile();
    return {};
}

// Numbers of a ZIP archive, the lowest byte first.
class Record {
public:
    Record& u16(std::uint64_t value) { return add(value, 2); }
    Record& u32(std::uint64_t value) { return add(value, 4); }
    Record& name(const std::string& name) {
        append(bytes_, std::as_bytes(std::span(name)));
        return *this;
    }
    std::span<const std::byte> bytes() const { return bytes_; }

private:
    Record& add(std::uint64_t value, unsigned length) {
        for (unsigned i = 0; i < length; ++i)
            bytes_.push_back(static_cast<std::byte>(value >> (8 * i) & 0xFFU));
        return *this;
    }
    std::vector<std::byte> bytes_;
};

// What the header in front of an entry and its record in the directory have in common.
void describe(Record& record, const ZipEntry& entry) {
    const bool isAscii =
        std::ranges::all_of(entry.name, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
    constexpr unsigned utf8Name = 1U << 11U;
    record.u16(20).u16(isAscii ? 0 : utf8Name).u16(entry.method);
    record.u16(0).u16(0x21); // midnight on 1980-01-01
    record.u32(entry.crc).u32(entry.packedSize).u32(entry.size).u16(entry.name.size()).u16(0);
}

} // namespace

Result<std::vector<ZipEntry>> readZip(std::vector<std::byte> archive, const Limits& limits) {
    const auto storage = std::make_shared<const std::vector<std::byte>>(std::move(archive));
    const Error encrypted{ErrorCode::InvalidArgument,
                          "the file is protected with a password, and Editions cannot open such files",
                          {}};
    if (storage->empty())
        return damagedFile();
    Directory directory(*storage);
    if (!directory.isOpen()) {
        const mz_zip_error error = directory.error();
        if (error == MZ_ZIP_ALLOC_FAILED)
            throw std::bad_alloc();
        return error == MZ_ZIP_UNSUPPORTED_ENCRYPTION ? encrypted : damagedFile();
    }
    if (directory.size() > limits.zipEntries)
        return tooMany("parts of the file", limits.zipEntries);

    std::vector<ZipEntry> entries;
    entries.reserve(directory.size());
    std::uint64_t allPacked = 0;
    for (mz_uint i = 0; i < directory.size(); ++i) {
        mz_zip_archive_file_stat about{};
        if (!directory.describe(i, about))
            return damagedFile();
        if (about.m_is_encrypted != 0)
            return encrypted;
        // miniz refuses this too, but not with sizes of 64 bits, nor if a stored entry has a time. An archive
        // written from such an entry could not be opened.
        const bool isContradiction =
            about.m_comp_size == 0 ? about.m_uncomp_size != 0
                                   : about.m_method == stored && about.m_comp_size != about.m_uncomp_size;
        const auto offset = dataOffset(*storage, about.m_local_header_ofs, about.m_comp_size);
        if (!offset || isContradiction || about.m_uncomp_size > most32)
            return damagedFile();
        ZipEntry entry;
        entry.name = directory.name(i);
        entry.method = about.m_method;
        entry.crc = about.m_crc32;
        entry.size = about.m_uncomp_size;
        entry.storage = storage;
        entry.offset = *offset;
        entry.packedSize = static_cast<std::size_t>(about.m_comp_size); // not more than the archive
        // Entries that share bytes make a small file write a huge one. Without that, all fit side by side.
        allPacked += entry.packedSize;
        if (allPacked > storage->size())
            return damagedFile();
        entries.push_back(std::move(entry));
    }
    return entries;
}

Result<std::vector<std::byte>> unpack(const ZipEntry& entry, std::uint64_t most, const CancelToken& cancel) {
    std::vector<std::byte> bytes;
    std::uint64_t unpacked = 0;
    const auto result = unpackTo(entry, most, unpacked, cancel,
                                 [&](std::span<const std::byte> piece) { append(bytes, piece); });
    if (!result)
        return result.error();
    return bytes;
}

Result<void> checkEntry(const ZipEntry& entry, std::uint64_t most, std::uint64_t& unpacked,
                        const CancelToken& cancel) {
    return unpackTo(entry, most, unpacked, cancel, [](std::span<const std::byte>) {});
}

Result<ZipEntry> pack(std::string name, std::vector<std::byte> bytes, const CancelToken& cancel) {
    ZipEntry entry;
    entry.name = std::move(name);
    entry.size = bytes.size();

    const auto deflator = std::make_unique<tdefl_compressor>();
    constexpr int level = 6;
    const mz_uint flags = tdefl_create_comp_flags_from_zip_params(level, -15, MZ_DEFAULT_STRATEGY);
    tdefl_init(deflator.get(), nullptr, nullptr, static_cast<int>(flags));
    std::vector<std::byte> packed, piece(pieceSize);
    std::span<const std::byte> rest = bytes;
    std::uint32_t crc = MZ_CRC32_INIT;
    for (tdefl_status status = TDEFL_STATUS_OKAY;
         status != TDEFL_STATUS_DONE && packed.size() < bytes.size();) {
        if (cancel.stop_requested())
            return cancelledError();
        std::size_t inLength = std::min(rest.size(), pieceSize), outLength = piece.size();
        const tdefl_flush flush = inLength == rest.size() ? TDEFL_FINISH : TDEFL_NO_FLUSH;
        status = tdefl_compress(deflator.get(), rest.data(), &inLength, piece.data(), &outLength, flush);
        if (status < 0)
            return Error{ErrorCode::InvalidArgument, "a part of the file cannot be packed", entry.name};
        rest = rest.subspan(inLength);
        append(packed, std::span(piece).first(outLength));
    }
    for (rest = bytes; !rest.empty(); rest = rest.subspan(std::min(pieceSize, rest.size()))) {
        if (cancel.stop_requested())
            return cancelledError();
        crc = crcAfter(crc, rest.first(std::min(pieceSize, rest.size())));
    }
    if (cancel.stop_requested())
        return cancelledError();
    entry.crc = crc;
    entry.method = packed.size() < bytes.size() ? deflated : stored;
    if (entry.method == deflated)
        packed.shrink_to_fit();
    entry.storage =
        std::make_shared<const std::vector<std::byte>>(std::move(entry.method == deflated ? packed : bytes));
    entry.packedSize = entry.storage->size();
    return entry;
}

Result<void> writeZip(std::span<const ZipEntry> entries, ByteSink& sink, const CancelToken& cancel) {
    constexpr std::size_t mostEntries = std::numeric_limits<std::uint16_t>::max() - 1;
    if (entries.size() > mostEntries)
        return tooMany("parts of the file", mostEntries);
    std::uint64_t all = 22;
    bool fits = true;
    for (const ZipEntry& entry : entries) {
        all += 30 + 46 + 2 * std::uint64_t{entry.name.size()} + entry.packedSize;
        fits = fits && entry.size <= most32;
    }
    if (!fits || all > most32)
        return tooLarge("the file", most32);

    Record directory;
    std::uint64_t offset = 0;
    const auto write = [&](std::span<const std::byte> bytes) {
        offset += bytes.size();
        return sink.write(bytes);
    };
    for (const ZipEntry& entry : entries) {
        directory.u32(0x02014B50).u16(20);
        describe(directory, entry);
        directory.u16(0).u16(0).u16(0).u32(0).u32(offset).name(entry.name);
        Record header;
        header.u32(0x04034B50);
        describe(header, entry);
        header.name(entry.name);
        if (const auto written = write(header.bytes()); !written)
            return written;
        for (auto rest = entry.packed(); !rest.empty();) {
            if (cancel.stop_requested())
                return cancelledError();
            const auto piece = rest.first(std::min(rest.size(), std::size_t{1} << 20U));
            if (const auto written = write(piece); !written)
                return written;
            rest = rest.subspan(piece.size());
        }
    }
    if (cancel.stop_requested())
        return cancelledError();
    const std::uint64_t start = offset;
    if (const auto written = write(directory.bytes()); !written)
        return written;
    Record end;
    end.u32(0x06054B50).u16(0).u16(0).u16(entries.size()).u16(entries.size());
    end.u32(directory.bytes().size()).u32(start).u16(0);
    return write(end.bytes());
}

} // namespace de
