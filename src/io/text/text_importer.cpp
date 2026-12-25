#include "io/text/text_importer.h"

#include "io/base/text_form.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace de {

namespace {

// A line, of which each form feed becomes a page break.
Paragraph paragraphOf(std::u16string_view line, BlockId id) {
    static const InlineObject pageBreak = std::make_shared<const Break>();
    Paragraph result;
    result.id = id;
    result.text = line;
    for (char16_t& unit : result.text)
        if (unit == u'\f') {
            unit = objectCharacter;
            result.objects.push_back(pageBreak);
        }
    if (!line.empty()) {
        Run run;
        run.end = static_cast<std::uint32_t>(line.size());
        result.runs.push_back(std::move(run));
    }
    return result;
}

} // namespace

Result<ImportResult> TextImporter::read(ByteSource& source, const Limits& limits, const CancelToken& cancel) {
    try {
        ImportResult result;
        Result<DecodedText> decoded = [&]() -> Result<DecodedText> {
            const auto bytes = readAll(source, limits.textFile, cancel);
            return bytes ? decodeText(bytes.value(), result.report) : bytes.error();
        }();
        if (!decoded)
            return decoded.error();
        result.form = decoded.value().form;

        const std::u16string_view text(decoded.value().text);
        std::vector<Block> blocks;
        std::size_t inlines = 0;
        for (std::size_t start = 0; start <= text.size();) {
            if (cancel.stop_requested())
                return cancelledError();
            if (blocks.size() == limits.document.blocks)
                return tooMany("paragraphs", limits.document.blocks);
            const std::size_t end = std::min(text.find(u'\n', start), text.size());
            Paragraph paragraph = paragraphOf(text.substr(start, end - start), {blocks.size() + 1});
            inlines += paragraph.runs.size() + paragraph.objects.size();
            if (inlines > limits.document.inlines)
                return tooMany("pieces of text", limits.document.inlines);
            blocks.emplace_back(std::make_shared<const Paragraph>(std::move(paragraph)));
            start = end + 1;
        }

        result.document = blank_;
        Story body = *blank_.stories->body();
        body.blocks = BlockList(blocks);
        result.document.stories = std::make_shared<const StoryMap>(
            blank_.stories->with(body.id, std::make_shared<const Story>(body)));
        return result;
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "open a text file"};
    }
}

} // namespace de
