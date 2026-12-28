#pragma once

#include "core/base/result.h"
#include "core/model/inline.h"
#include "io/base/loss_report.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace de {

enum class TextEncoding : std::uint8_t { Utf8, Utf16Little, Utf16Big };
enum class LineEnding : std::uint8_t { Lf, CrLf, Cr };

// A picture of the document that a Markdown file names. Writers know it again by its bytes.
struct NamedPicture {
    Blob blob;
    std::string address; // as in the file
};

// What a text file is like beside its text, so that saving keeps it. A plain value.
struct TextForm {
    TextEncoding encoding = TextEncoding::Utf8;
    bool hasBom = false;
    LineEnding lineEnding = LineEnding::Lf;
    std::vector<NamedPicture> pictures = {};
    // Of a Markdown file, with a newline at the end of each line: what the document does not show.
    std::string frontMatter = {};
    std::string definitions = {}; // of links, those that nothing uses
};

// Text with a newline at the end of each line, whatever the file has.
struct DecodedText {
    std::u16string text; // legal (SPEC 4.1), but for form feeds
    TextForm form;
};
// UTF-8 with or without a BOM, of which a few bytes may be broken, and UTF-16 with one. All else is taken for
// Windows-1252. The report says what is not kept. Fails for what is no text.
Result<DecodedText> decodeText(std::span<const std::byte> bytes, LossReport& report);

// The other way.
std::string encodeText(std::u16string_view text, const TextForm& form);

} // namespace de
