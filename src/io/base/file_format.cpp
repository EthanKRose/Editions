#include "io/base/file_format.h"

#include <algorithm>
#include <array>
#include <string>

namespace de {

namespace {

std::optional<FileFormat> formatOf(std::string_view content, std::string extension) {
    if (content.starts_with("PK\x03\x04") || content == "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1")
        return FileFormat::Docx;
    if (content.starts_with("{\\rtf"))
        return FileFormat::Rtf;

    std::ranges::transform(extension, extension.begin(),
                           [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    if (extension == "docx")
        return FileFormat::Docx;
    if (extension == "rtf")
        return FileFormat::Rtf;
    if (extension == "md" || extension == "markdown")
        return FileFormat::Markdown;
    if (extension == "txt")
        return FileFormat::Text;
    return {};
}

} // namespace

Result<std::optional<FileFormat>> recognizeFormat(ByteSource& source, std::string_view extension) {
    std::array<std::byte, 8> start{};
    std::size_t length = 0;
    while (length < start.size()) {
        const auto read = source.read(length, std::span(start).subspan(length));
        if (!read)
            return read.error();
        if (read.value() == 0)
            break;
        length += read.value();
    }
    std::string content;
    for (const std::byte byte : std::span(start).first(length))
        content += static_cast<char>(byte);
    return formatOf(content, std::string(extension));
}

} // namespace de
