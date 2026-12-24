#pragma once

#include "core/base/result.h"
#include "io/base/cancel_token.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace de {

// Where an importer reads from, such as a file. Whoever calls read() keeps it alive meanwhile.
class ByteSource {
public:
    ByteSource() = default;
    virtual ~ByteSource() = default;
    ByteSource(const ByteSource&) = delete;
    ByteSource(ByteSource&&) = delete;
    ByteSource& operator=(const ByteSource&) = delete;
    ByteSource& operator=(ByteSource&&) = delete;

    // Copies what is at the offset and says how much that was: less than asked for is allowed, and 0 means
    // that the end is reached.
    virtual Result<std::size_t> read(std::uint64_t offset, std::span<std::byte> into) = 0;
};

// Where an exporter writes to, in order. It never knows the file of the user (SPEC 8.7).
class ByteSink {
public:
    ByteSink() = default;
    virtual ~ByteSink() = default;
    ByteSink(const ByteSink&) = delete;
    ByteSink(ByteSink&&) = delete;
    ByteSink& operator=(const ByteSink&) = delete;
    ByteSink& operator=(ByteSink&&) = delete;

    // Takes all of it or fails. After a failure nothing more is written.
    virtual Result<void> write(std::span<const std::byte> bytes) = 0;
};

// Reads from memory, which must outlive it: the clipboard, tests.
class MemorySource : public ByteSource {
public:
    explicit MemorySource(std::span<const std::byte> bytes) : bytes_(bytes) {}
    Result<std::size_t> read(std::uint64_t offset, std::span<std::byte> into) override;

private:
    std::span<const std::byte> bytes_;
};

// Keeps in memory what is written.
class MemorySink : public ByteSink {
public:
    Result<void> write(std::span<const std::byte> bytes) override;
    const std::vector<std::byte>& bytes() const { return bytes_; }

private:
    std::vector<std::byte> bytes_;
};

// Everything from the source. Fails if that is more than `most` bytes, or if the source fails or the work is
// cancelled. May throw std::bad_alloc.
Result<std::vector<std::byte>> readAll(ByteSource& source, std::size_t most, const CancelToken& cancel = {});

} // namespace de
