#include "io/base/byte_stream.h"

#include "io/base/limits.h"

#include <algorithm>

namespace de {

Result<std::size_t> MemorySource::read(std::uint64_t offset, std::span<std::byte> into) {
    if (offset >= bytes_.size())
        return std::size_t{0};
    const auto rest = bytes_.subspan(static_cast<std::size_t>(offset));
    const std::size_t length = std::min(rest.size(), into.size());
    std::copy_n(rest.begin(), length, into.begin());
    return length;
}

Result<void> MemorySink::write(std::span<const std::byte> bytes) {
    const std::size_t old = bytes_.size();
    bytes_.resize(old + bytes.size()); // GCC 13 warns falsely about an insert at the end
    std::ranges::copy(bytes, bytes_.begin() + static_cast<std::ptrdiff_t>(old));
    return {};
}

Result<std::vector<std::byte>> readAll(ByteSource& source, std::size_t most, const CancelToken& cancel) {
    constexpr std::size_t firstPiece = std::size_t{64} * 1024;
    std::vector<std::byte> bytes;
    std::size_t length = 0;
    while (true) {
        if (cancel.stop_requested())
            return cancelledError();
        if (length == bytes.size()) // one byte above the limit shows that there is more
            bytes.resize(std::min(most + 1, std::max(firstPiece, 2 * length)));
        const auto read = source.read(length, std::span(bytes).subspan(length));
        if (!read)
            return read.error();
        if (read.value() == 0)
            break;
        length += read.value();
        if (length > most)
            return tooLarge("the file", most);
    }
    bytes.resize(length);
    return bytes;
}

} // namespace de
