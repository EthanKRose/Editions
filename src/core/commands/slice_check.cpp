#include "core/commands/slice_check.h"

#include "core/base/document_limits.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace de {

namespace {

constexpr DocumentLimits limits;

// Remembers the first problem and then stops. Its own recursion ends at the limits that it checks.
class SliceChecker {
public:
    std::optional<Error> problem;

    void blocks(const BlockList& list, std::size_t depth) {
        for (const Block& block : list) {
            if (problem)
                return;
            std::visit([&](const auto& node) { node ? check(*node, depth) : fail("a block is missing"); },
                       block);
        }
    }

private:
    void fail(std::string message) {
        if (!problem)
            problem = Error{ErrorCode::InvalidArgument, std::move(message), "slice"};
    }
    void exceed(const std::string& limit, std::uint64_t most) {
        if (!problem)
            problem = Error{ErrorCode::LimitExceeded, limit + ": at most " + std::to_string(most), "slice"};
    }
    void keep(const Result<void>& checked) {
        if (!checked && !problem)
            problem = checked.error();
    }

    // Blocks in a node at this depth.
    void inside(const BlockList& children, std::size_t depth) {
        if (children.empty())
            fail("a cell or container is empty");
        blocks(children, depth);
    }
    bool mayNest(std::size_t depth) {
        if (depth >= limits.blockNesting)
            exceed("nesting of tables, content controls and contents lists", limits.blockNesting);
        return !problem;
    }

    void check(const Paragraph& paragraph, std::size_t /*depth*/) {
        keep(checkAttrs(attrsOf(paragraph), paragraph.id));
        content(paragraph.text, paragraph.runs, paragraph.objects, paragraph.id, 0);
    }
    void check(const OpaqueBlock& block, std::size_t /*depth*/) {
        if (!block.xml)
            fail("preserved XML is missing");
    }
    void check(const Wrapper& wrapper, std::size_t depth) {
        if (!wrapper.shell)
            fail("a content control is missing");
        else if (mayNest(depth))
            inside(wrapper.children, depth + 1);
    }
    void check(const FieldBlock& block, std::size_t depth) {
        if (!block.field)
            fail("a field is missing");
        else if (mayNest(depth))
            inside(block.children, depth + 1);
    }
    void check(const Table& table, std::size_t depth) {
        if (!table.props)
            fail("the properties of a table are missing");
        if (!mayNest(depth))
            return;
        columns(table.grid.size());
        for (const Ref<Row>& row : table.rows) {
            if (problem)
                return;
            if (!row || !row->props) {
                fail("a row or its properties are missing");
                return;
            }
            std::uint64_t width =
                std::uint64_t{row->props->gridBefore.value_or(0)} + row->props->gridAfter.value_or(0);
            for (const Ref<Cell>& cell : row->cells) {
                if (!cell || !cell->props) {
                    fail("a cell or its properties are missing");
                    return;
                }
                width += std::max(cell->props->gridSpan.value_or(1), 1U);
                inside(cell->children, depth + 1);
            }
            columns(width);
        }
    }
    void columns(std::uint64_t count) {
        if (count > limits.tableColumns)
            exceed("table columns", limits.tableColumns);
    }

    void content(const std::u16string& text, const std::vector<Run>& runs,
                 const std::vector<InlineObject>& objects, BlockId paragraph, std::size_t fields) {
        keep(checkContent(text, runs, objects, paragraph));
        for (const InlineObject& object : objects) {
            if (problem)
                return;
            if (isNull(object))
                fail("an inline object is missing");
            else if (const auto* image = std::get_if<Ref<Image>>(&object))
                check(**image);
            else if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object); opaque && !(*opaque)->xml)
                fail("preserved XML is missing");
            else if (const auto* field = std::get_if<Ref<Field>>(&object))
                check(**field, paragraph, fields);
        }
    }
    void check(const Image& image) {
        if (std::uint64_t{image.pixelWidth} * image.pixelHeight > limits.imagePixels)
            exceed("pixels of an image", limits.imagePixels);
    }
    void check(const Field& field, BlockId paragraph, std::size_t fields) {
        if (fields >= limits.fieldNesting)
            exceed("nesting of fields", limits.fieldNesting);
        else
            content(field.cached.text, field.cached.runs, field.cached.objects, paragraph, fields + 1);
    }
};

} // namespace

Result<void> checkSlice(const Slice& slice, std::size_t depth) {
    const Document& content = slice.content;
    if (!content.stories || !content.styles || !content.numbering || !content.anchors || !content.comments)
        return Error{ErrorCode::InvalidArgument, "a part is missing", "slice"};
    SliceChecker checker;
    const Ref<Story> body = content.stories->body();
    for (const Ref<Story>& story : content.stories->all()) {
        if (!story)
            return Error{ErrorCode::InvalidArgument, "a story is missing", "slice"};
        checker.blocks(story->blocks, story == body ? depth : 0);
    }
    if (checker.problem)
        return *std::move(checker.problem);
    return {};
}

} // namespace de
