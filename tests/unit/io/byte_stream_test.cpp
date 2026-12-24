#include "io/base/byte_stream.h"
#include "io/base/limits.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <stop_token>
#include <vector>

namespace {

// Gives one byte at a time, and fails or goes on without an end if told to.
class SlowSource : public de::ByteSource {
public:
    explicit SlowSource(std::uint64_t failsAt) : failsAt_(failsAt) {}
    de::Result<std::size_t> read(std::uint64_t offset, std::span<std::byte> into) override {
        if (offset == failsAt_)
            return de::Error{de::ErrorCode::InvalidArgument, "the disk is gone", {}};
        into[0] = std::byte(offset % 256);
        return std::size_t{1};
    }

private:
    std::uint64_t failsAt_;
};

} // namespace

TEST_CASE("all bytes are read up to the limit and none above it") {
    std::vector<std::byte> bytes(100'000);
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = std::byte(i * 7 % 256);
    de::MemorySource source(bytes);
    const auto all = de::readAll(source, bytes.size());
    REQUIRE(all.ok());
    CHECK(all.value() == bytes);

    const auto tooMuch = de::readAll(source, bytes.size() - 1);
    REQUIRE_FALSE(tooMuch.ok());
    CHECK(tooMuch.error().code == de::ErrorCode::LimitExceeded);
    CHECK(tooMuch.error().message == "the file: at most 99999 bytes");

    de::MemorySource nothing({});
    CHECK(de::readAll(nothing, 0).value().empty());
}

TEST_CASE("a source without an end is read no further than the limit") {
    SlowSource source(1'000'000);
    CHECK(de::readAll(source, 1000).error().code == de::ErrorCode::LimitExceeded);
}

TEST_CASE("an error of the source and a cancellation end the reading") {
    SlowSource source(500);
    CHECK(de::readAll(source, 1000).error().message == "the disk is gone");
    std::stop_source stop;
    stop.request_stop();
    CHECK(de::readAll(source, 1000, stop.get_token()).error().message == de::cancelledError().message);
}

TEST_CASE("a limit is named with its size") {
    CHECK(de::tooLarge("the file", de::Limits{}.docxFile).message == "the file: at most 512 MB");
    CHECK(de::tooMany("ZIP entries", de::Limits{}.zipEntries).message == "ZIP entries: at most 10000");
}

TEST_CASE("the limits are those of the specification") {
    constexpr de::Limits limits;
    constexpr std::size_t megabyte = std::size_t{1024} * 1024;
    CHECK(limits.docxFile == 512 * megabyte);
    CHECK(limits.rtfFile == 256 * megabyte);
    CHECK(limits.textFile == 64 * megabyte);
    CHECK(limits.unpacked == 1024 * megabyte);
    CHECK(limits.xmlPart == 128 * megabyte);
    CHECK(limits.mediaPart == 256 * megabyte);
    CHECK(limits.zipEntries == 10'000);
    CHECK(limits.xmlDepth == 256);
    CHECK(limits.xmlElements == 10'000'000);
    CHECK(limits.relationships == 20'000);
    CHECK(limits.rtfDepth == 256);
}

TEST_CASE("what is written to memory is kept in order") {
    de::MemorySink sink;
    const std::vector<std::byte> one{std::byte{1}}, two{std::byte{2}, std::byte{3}};
    REQUIRE(sink.write(one).ok());
    REQUIRE(sink.write(two).ok());
    CHECK(sink.bytes() == std::vector{std::byte{1}, std::byte{2}, std::byte{3}});
}
