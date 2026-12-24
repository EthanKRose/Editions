#include "io/base/file_format.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

using de::FileFormat;
using namespace std::string_view_literals;

namespace {

std::optional<FileFormat> formatOf(std::string_view content, std::string_view extension) {
    de::MemorySource source(std::as_bytes(std::span(content)));
    return de::recognizeFormat(source, extension).value();
}

class BrokenSource : public de::ByteSource {
public:
    de::Result<std::size_t> read(std::uint64_t, std::span<std::byte>) override {
        return de::Error{de::ErrorCode::InvalidArgument, "the disk is gone", {}};
    }
};

} // namespace

TEST_CASE("the content of a file counts more than its name") {
    CHECK(formatOf("PK\x03\x04 and so on", "txt") == FileFormat::Docx);
    CHECK(formatOf("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", "txt") == FileFormat::Docx); // refused there
    CHECK(formatOf("{\\rtf1\\ansi x}", "docx") == FileFormat::Rtf);
}

TEST_CASE("the name decides if the content does not") {
    CHECK(formatOf("text", "TXT") == FileFormat::Text);
    CHECK(formatOf("text", "md") == FileFormat::Markdown);
    CHECK(formatOf("text", "Markdown") == FileFormat::Markdown);
    CHECK(formatOf("text", "docx") == FileFormat::Docx);
    CHECK(formatOf("", "rtf") == FileFormat::Rtf);
    CHECK(formatOf("PK", "txt") == FileFormat::Text); // too short for the signature
    CHECK(formatOf("text", "png") == std::nullopt);
    CHECK(formatOf("text", "") == std::nullopt);
}

TEST_CASE("a file that cannot be read has no format") {
    BrokenSource source;
    CHECK(de::recognizeFormat(source, "txt").error().message == "the disk is gone");
}
