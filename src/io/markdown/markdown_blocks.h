#pragma once

#include "core/base/result.h"
#include "core/base/units.h"
#include "core/model/document.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "io/base/limits.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace de {

// Internal to the Markdown reader.

// Ends the reading. Caught before the code of md4c, which is C, and by the importer.
struct MarkdownStopped : std::exception {
    explicit MarkdownStopped(Error why) : error(std::move(why)) {}
    Error error;
};

// How some text looks.
struct MarkdownLook {
    enum : std::uint8_t { Bold = 1, Italic = 2, Strike = 4, Code = 8, Picture = 16 };
    std::uint8_t marks = 0;
    Ref<Link> link;
};

// What a paragraph is.
struct MarkdownShape {
    NumId list = {}; // 0: none. First, as it tells most shapes apart
    StyleId style = {};
    std::uint32_t level = 0;
    std::uint32_t indent = 0; // half inches; 0: that of the style or list
    Alignment alignment = Alignment::Start;
    bool isLine = false; // only a line

    friend auto operator<=>(const MarkdownShape&, const MarkdownShape&) = default;
};

// Makes the blocks, lists and styles of a document, and keeps to the limits: what goes over one throws
// MarkdownStopped. Equal properties are shared.
class MarkdownBlocks {
public:
    MarkdownBlocks(const Document& blank, const Limits& limits);

    // The content of the next paragraph.
    void add(std::u16string_view text, const MarkdownLook& look);
    void add(const Ref<Image>& image, const MarkdownLook& look);
    bool hasContent() const { return !text_.empty(); }
    void endParagraph(const MarkdownShape& shape);
    // The same for a block of code. Two of one style that touch would become one at a save, so an empty
    // paragraph comes between them.
    void endCode(const MarkdownShape& shape);

    // Between these, paragraphs go into the cells.
    void startTable(std::size_t columns);
    void endCell(const MarkdownShape& shape); // with what was added since the last one
    void endRow(bool isHeader);
    void endTable();

    NumId bullets();
    NumId numbers(std::uint32_t level, std::uint32_t start); // a list of its own
    StyleId styleOf(std::u16string_view name);               // of markdown_names.h

    Document finish();

private:
    BlockId nextId();
    void countInline();
    Ref<RunProps> propsOf(const MarkdownLook& look);
    Paragraph paragraph(const MarkdownShape& shape);
    void append(Block block);

    const Document& blank_;
    const Limits& limits_;
    std::vector<Block> blocks_;
    std::size_t ids_ = 0, inlines_ = 0;
    bool endsWithTable_ = false;
    StyleId lastCode_; // if the last block is one of code, and no item of a list

    std::u16string text_;
    std::vector<Run> runs_;
    std::vector<InlineObject> objects_;

    std::vector<Emu> grid_;
    Ref<CellProps> cellProps_;
    std::vector<Ref<Row>> rows_;
    std::vector<Ref<Cell>> cells_;

    std::array<Ref<RunProps>, 64> looks_{};
    std::map<MarkdownShape, Ref<ParagraphProps>> shapes_;
    StyleSheet styles_;
    std::map<std::u16string, StyleId, std::less<>> made_; // styles by name
    Numbering numbering_;
    NumId bullets_;
};

} // namespace de
