#include "io/docx/zip.h"
#include "support/zip.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::uint64_t enough = 1'000'000;

std::vector<std::byte> bytes(std::string_view text) {
    const auto view = std::as_bytes(std::span(text));
    return {view.begin(), view.end()};
}

std::string text(std::span<const std::byte> bytes) {
    std::string result;
    for (const std::byte byte : bytes)
        result += static_cast<char>(byte);
    return result;
}

de::Result<std::vector<de::ZipEntry>> read(const std::string& archive, const de::Limits& limits = {}) {
    return de::readZip(bytes(archive), limits);
}

// An archive with one deflated entry, changed by `change`.
template <class Change> de::ZipEntry entryWith(const std::string& content, Change change) {
    const de::ZipEntry packed = de::pack("a", bytes(content)).value();
    RawEntry raw{"a", text(packed.packed()), packed.method, 0, packed.crc, packed.size};
    change(raw);
    return read(zipOf({raw})).value().at(0);
}

constexpr auto damaged = "the file is damaged or not complete";

} // namespace

TEST_CASE("entries are read as the directory lists them, and unpacked when asked") {
    const auto entries = read(zipOf({{"b.txt", "stored"}, {"A/c", ""}}));
    REQUIRE(entries.ok());
    REQUIRE(entries.value().size() == 2);
    CHECK(entries.value()[0].name == "b.txt");
    CHECK(text(de::unpack(entries.value()[0], enough).value()) == "stored");
    CHECK(de::unpack(entries.value()[1], 0).value().empty());
}

TEST_CASE("entries of streamed and of 64-bit archives are read") {
    RawEntry streamed{"a", "streamed"}, large{"b", "large"};
    streamed.isStreamed = true;
    large.isZip64 = true;
    const auto entries = read(zipOf({streamed, large}));
    REQUIRE(entries.ok());
    CHECK(text(de::unpack(entries.value().at(0), enough).value()) == "streamed");
    CHECK(text(de::unpack(entries.value().at(1), enough).value()) == "large");
}

TEST_CASE("sizes and places outside the archive are refused, also those of 64 bits") {
    for (const std::uint64_t huge :
         {std::uint64_t{1000}, std::uint64_t{0xFFFFFFFE}, ~std::uint64_t{0}, ~std::uint64_t{0} - 30}) {
        for (const bool isZip64 : {false, true}) {
            CAPTURE(huge, isZip64);
            RawEntry entry{"a", "content"};
            entry.isZip64 = isZip64;
            entry.offset = huge;
            CHECK_FALSE(read(zipOf({entry})).ok());
            entry.offset = {};
            entry.packedSize = huge;
            CHECK_FALSE(read(zipOf({entry})).ok());
        }
    }
}

TEST_CASE("an entry whose sizes contradict each other is refused") { // found by libFuzzer
    // miniz does so for some of them only. We could open such a file, but not the one that we write from it.
    for (const bool isZip64 : {false, true}) {
        CAPTURE(isZip64);
        RawEntry entry{"a", "stored"};
        entry.isZip64 = isZip64;
        entry.size = 1000;
        CHECK(read(zipOf({entry})).error().message == damaged);
        entry = {"a", "", 8};
        entry.isZip64 = isZip64;
        entry.size = 1000;
        CHECK(read(zipOf({entry})).error().message == damaged);
    }
}

TEST_CASE("an entry that claims more than an archive of ours can say is refused") {
    // It would be damaged, since no part may be that large, but could not be written as it is.
    RawEntry entry{"a", "stored", 8};
    entry.isZip64 = true;
    entry.size = 0xFFFFFFFE;
    CHECK(read(zipOf({entry})).ok());
    entry.size = 0xFFFFFFFF;
    CHECK_FALSE(read(zipOf({entry})).ok());
}

TEST_CASE("packed bytes come back the same, and are stored if packing does not help") {
    std::string noise;
    std::uint32_t state = 1;
    for (int i = 0; i < 100'000; ++i)
        noise += static_cast<char>(static_cast<unsigned char>((state = state * 1664525 + 1013904223) >> 24U));
    const std::string even(300'000, 'x');
    std::string mixed = noise;
    mixed += even;
    mixed += noise;
    for (const std::string& content : {std::string(), std::string("a"), noise, even, mixed}) {
        const auto entry = de::pack("name", bytes(content));
        REQUIRE(entry.ok());
        CHECK(entry.value().size == content.size());
        CHECK(entry.value().crc == crcOf(content));
        CHECK(entry.value().packedSize <= content.size());
        CHECK(text(de::unpack(entry.value(), content.size()).value()) == content);
    }
    CHECK(de::pack("name", bytes(noise)).value().method == 0);
    CHECK(de::pack("name", bytes(even)).value().packedSize < 1000);
    // No time is spent on a photo.
    const auto photo = de::pack("name", bytes("\xFF\xD8\xFF" + even)).value();
    CHECK(photo.method == 0);
    CHECK(text(de::unpack(photo, 1'000'000).value()) == "\xFF\xD8\xFF" + even);
}

TEST_CASE("unpacking stops at the limit, whatever size the entry claims") {
    const std::string content(200'000, 'x');
    for (const std::uint64_t claimed :
         {std::uint64_t{200'000}, std::uint64_t{10}, std::uint64_t{0xFFFFFFF0}}) {
        CAPTURE(claimed);
        const auto entry = entryWith(content, [&](RawEntry& raw) { raw.size = claimed; });
        std::uint64_t unpacked = 0;
        const auto above = de::checkEntry(entry, content.size() - 1, unpacked);
        REQUIRE_FALSE(above.ok());
        CHECK(above.error().code == de::ErrorCode::LimitExceeded);
        CHECK(unpacked <= content.size());
        CHECK(de::unpack(entry, content.size() - 1).error().code == de::ErrorCode::LimitExceeded);

        const auto within = de::unpack(entry, content.size());
        CHECK(within.ok() == (claimed == content.size()));
        if (!within)
            CHECK(within.error().message == damaged);
    }
    const auto stored = read(zipOf({{"a", content}})).value().at(0);
    CHECK(de::unpack(stored, content.size()).ok());
    CHECK(de::unpack(stored, content.size() - 1).error().code == de::ErrorCode::LimitExceeded);
}

TEST_CASE("an entry with damaged content cannot be unpacked") {
    const std::string content = "some text, some text, some text, some text";
    std::uint64_t unpacked = 0;
    const auto isDamaged = [&](const de::ZipEntry& entry) {
        const auto result = de::checkEntry(entry, enough, unpacked);
        return !result && result.error().message == damaged;
    };
    CHECK_FALSE(isDamaged(entryWith(content, [](RawEntry&) {})));
    CHECK(isDamaged(entryWith(content, [](RawEntry& raw) { raw.crc = 1; })));
    CHECK(isDamaged(entryWith(content, [](RawEntry& raw) { raw.packed.resize(raw.packed.size() / 2); })));
    CHECK(isDamaged(entryWith(content, [](RawEntry& raw) { raw.packed = "\xFF\xFF\xFF"; })));
    CHECK(isDamaged(entryWith(content, [](RawEntry& raw) { raw.method = 12; }))); // bzip2
}

TEST_CASE("an archive may have as many entries as the limit and no more") {
    de::Limits limits;
    limits.zipEntries = 3;
    std::vector<RawEntry> raw{{"a", ""}, {"b", ""}, {"c", ""}};
    CHECK(read(zipOf(raw), limits).ok());
    raw.push_back({"d", ""});
    CHECK(read(zipOf(raw), limits).error().message == "parts of the file: at most 3");
}

TEST_CASE("an encrypted entry is refused as such") {
    RawEntry entry{"a", "secret"};
    entry.flags = 1;
    CHECK(read(zipOf({entry})).error().message.find("password") != std::string::npos);
}

TEST_CASE("entries that share their bytes are refused") {
    // Each is small in the file, and copying them would write many times as much.
    RawEntry second{"a", ""};
    second.offset = 0;
    second.packedSize = 1000;
    second.size = 1000;
    second.crc = crcOf(std::string(1000, 'x'));
    CHECK(read(zipOf({{"a", std::string(1000, 'x')}, second, second})).error().message == damaged);
}

TEST_CASE("an archive that was cut off anywhere is refused") {
    const std::string archive = zipOf({{"a", "first"}, {"b", "second"}});
    CHECK(read(archive).ok());
    for (std::size_t length = 0; length < archive.size(); ++length) {
        CAPTURE(length);
        const auto entries = read(archive.substr(0, length));
        REQUIRE_FALSE(entries.ok());
        CHECK(entries.error().message == damaged);
    }
}

TEST_CASE("a file without a directory at its end is refused") {
    // libFuzzer found that miniz asks for bytes before the file if it is a little longer than 4096 bytes. Its
    // own reading from memory then computes a wild pointer, which the undefined behaviour sanitizer reports.
    for (const std::size_t size : {1U, 21U, 22U, 4096U, 4097U, 4150U, 70'000U}) {
        CAPTURE(size);
        CHECK(read(std::string(size, 'x')).error().message == damaged);
    }
}

TEST_CASE("an archive is written with the packed bytes of its entries") {
    std::vector<de::ZipEntry> entries = read(zipOf({{"b", "stored"}, {"odd", "kept", 12}})).value();
    entries.push_back(de::pack("\xC3\xA9", bytes(std::string(1000, 'x'))).value());
    de::MemorySink sink;
    REQUIRE(de::writeZip(entries, sink).ok());
    const auto again = de::readZip(sink.bytes(), {});
    REQUIRE(again.ok());
    REQUIRE(again.value().size() == entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const de::ZipEntry &before = entries[i], &after = again.value()[i];
        CHECK(after.name == before.name);
        CHECK(after.method == before.method);
        CHECK(after.crc == before.crc);
        CHECK(after.size == before.size);
        CHECK(std::ranges::equal(after.packed(), before.packed()));
    }
    // The same bytes as a plain archive of the test has, which knows nothing of our code.
    de::MemorySink plain;
    REQUIRE(de::writeZip(read(zipOf({{"b", "stored"}, {"c", ""}})).value(), plain).ok());
    CHECK(text(plain.bytes()) == zipOf({{"b", "stored"}, {"c", ""}}));
}

TEST_CASE("an archive too large for its sizes is not begun") {
    const de::ZipEntry one = de::pack("a", std::vector<std::byte>(100)).value();
    de::MemorySink sink;
    CHECK(de::writeZip(std::vector<de::ZipEntry>(65'535, one), sink).error().code ==
          de::ErrorCode::LimitExceeded);

    de::ZipEntry large = one; // 5000 times the same megabyte
    large.storage = std::make_shared<const std::vector<std::byte>>(std::size_t{1} << 20U);
    large.offset = 0;
    large.packedSize = large.storage->size();
    CHECK(de::writeZip(std::vector<de::ZipEntry>(5000, large), sink).error().code ==
          de::ErrorCode::LimitExceeded);
    CHECK(sink.bytes().empty());
}

TEST_CASE("a name longer than an archive can say is not written, nor read") {
    de::MemorySink sink;
    de::ZipEntry entry = de::pack(std::string(65'535, 'a'), {}).value();
    CHECK(de::writeZip(std::vector{entry}, sink).ok());
    entry.name += 'a';
    de::MemorySink none;
    CHECK(de::writeZip(std::vector{entry}, none).error().code == de::ErrorCode::LimitExceeded);
    CHECK(none.bytes().empty());
    // Of the code page of old archives, each byte becomes three.
    CHECK(read(zipOf({{std::string(21'845, '\xB0'), ""}})).ok());
    CHECK(read(zipOf({{std::string(21'846, '\xB0'), ""}})).error().message == damaged);
}

TEST_CASE("a name that is no UTF-8 is read in the code page of old archives") {
    constexpr std::uint16_t isUtf8 = 1U << 11U;
    const auto nameOf = [](const char* name, std::uint16_t flags) {
        return read(zipOf({{name, "", 0, flags}})).value().at(0).name;
    };
    CHECK(nameOf("caf\x82.png", 0) == "caf\xC3\xA9.png");
    CHECK(nameOf("\x80\xE1\xFE\xFF", 0) == "\xC3\x87\xC3\x9F\xE2\x96\xA0\xC2\xA0");
    CHECK(nameOf("caf\xC3\xA9.png", 0) == "caf\xC3\xA9.png"); // many programs forget the flag
    CHECK(nameOf("caf\x82.png", isUtf8) == "caf\x82.png");    // for the checks of names
}

TEST_CASE("packing, unpacking and writing end when they are cancelled or the sink fails") {
    std::stop_source stop;
    stop.request_stop();
    const std::string cancelled = de::cancelledError().message;
    const de::ZipEntry entry = de::pack("a", bytes("text")).value();
    CHECK(de::pack("a", bytes("text"), stop.get_token()).error().message == cancelled);
    CHECK(de::unpack(entry, enough, stop.get_token()).error().message == cancelled);
    de::MemorySink sink;
    CHECK(de::writeZip(std::vector{entry}, sink, stop.get_token()).error().message == cancelled);

    class FullDisk : public de::ByteSink {
    public:
        de::Result<void> write(std::span<const std::byte>) override {
            return de::Error{de::ErrorCode::InvalidArgument, "the disk is full", {}};
        }
    } full;
    CHECK(de::writeZip(std::vector{entry}, full).error().message == "the disk is full");
}
