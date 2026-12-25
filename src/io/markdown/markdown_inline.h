#pragma once

#include "core/model/ids.h"
#include "core/model/inline.h"
#include "io/markdown/markdown_blocks.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Internal to the Markdown writer: the text of one block.

struct MarkdownPiece {
    std::u16string text; // a newline is a line break
    MarkdownLook look;
};

enum class MarkdownPlace : std::uint8_t { Paragraph, ListItem, Heading, Cell };

// Adds the pieces to `out`, so that reading gives the same text with the same look, and characters that would
// be markup are only themselves. Lines after the first start with `prefix`. `seen` gets the text without
// spaces and pictures.
void appendMarkdown(std::string& out, std::u16string& seen, std::vector<MarkdownPiece> pieces,
                    MarkdownPlace place, std::string_view prefix);

// The text without spaces.
void appendSeen(std::u16string& seen, std::u16string_view text);

} // namespace de
