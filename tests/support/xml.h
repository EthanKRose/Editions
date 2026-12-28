#pragma once

#include "io/docx/xml.h"

#include <cstddef>
#include <span>
#include <string_view>

// XML from text in the source of a test.
inline std::span<const std::byte> bytesOf(std::string_view text) { return std::as_bytes(std::span(text)); }
namespace de::test {
using ::bytesOf; // or those of pictures.h would hide it
}

inline de::Result<de::XmlDocument> parseXml(std::string_view text, const de::Limits& limits = {}) {
    return de::XmlDocument::parse(bytesOf(text), limits);
}
