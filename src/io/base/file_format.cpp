#include "io/base/file_format.h"

#include <algorithm>
#include <array>
#include <string>

namespace de {

std::optional<FileFormat> formatOfExtension(std::string_view extension) {
    std::string name(extension);
    std::ranges::transform(name, name.begin(),
                           [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    if (name == "docx")
        return FileFormat::Docx;
    if (name == "rtf")
        return FileFormat::Rtf;
    if (name == "md" || name == "markdown")
        return FileFormat::Markdown;
    if (name == "txt")
        return FileFormat::Text;
    return {};
}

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
    if (content.starts_with("PK\x03\x04") || content == "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1")
        return std::optional(FileFormat::Docx);
    if (content.starts_with("{\\rtf"))
        return std::optional(FileFormat::Rtf);
    return formatOfExtension(extension);
}

} // namespace de
