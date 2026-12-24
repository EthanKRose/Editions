#include "core/base/document_limits.h"
#include "core/commands/cell_selection.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/slice.h"
#include "core/commands/slice_line.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

constexpr DocumentLimits limits;

// Recurses with the nesting of fields, which importers and commands cap (SPEC 8.6).
void appendPlain(std::u16string& result, const std::u16string& text,
                 const std::vector<InlineObject>& objects) {
    std::size_t object = 0;
    for (const char16_t unit : text) {
        if (unit != objectCharacter) {
            result += unit;
            continue;
        }
        const InlineObject& each = objects[object++];
        if (const auto* field = std::get_if<Ref<Field>>(&each))
            appendPlain(result, (*field)->cached.text, (*field)->cached.objects);
        else if (std::holds_alternative<Ref<Break>>(each))
            result += u'\n';
    }
}

Error tooLong(const std::string& what, std::size_t most, const std::string& unit) {
    return {ErrorCode::LimitExceeded, what + " more than " + std::to_string(most) + " " + unit, "paste"};
}

// The paragraphs of a text, each legal. The last one is empty if the text ends with a paragraph end, and then
// does not count for the limit.
Result<std::vector<std::u16string>> paragraphsOf(std::u16string_view text) {
    std::vector<std::u16string> result(1);
    for (std::size_t i = 0; i < text.size(); ++i) {
        switch (text[i]) {
        case u'\r':
            if (i + 1 < text.size() && text[i + 1] == u'\n')
                ++i;
            [[fallthrough]];
        case u'\n':
        case u'\f':
        case u'\u0085':
        case u'\u2029':
            if (result.size() == limits.pastedParagraphs && i + 1 < text.size())
                return tooLong("the text has", limits.pastedParagraphs, "paragraphs");
            result.emplace_back();
            break;
        case u'\v':
        case u'\u2028':
            result.back() += u'\n';
            break;
        default:
            result.back() += text[i];
        }
        if (result.back().size() > limits.pastedParagraph)
            return tooLong("the text has a paragraph of", limits.pastedParagraph, "characters");
    }
    for (std::u16string& each : result)
        each = typed(each);
    return result;
}

} // namespace

std::u16string plainText(const Slice& slice) {
    std::u16string result;
    if (slice.isEmpty())
        return result;
    DropReport dropped;
    const std::optional<Document> line = asOneLine(slice.content, !slice.openEnd, dropped, Hidden::LeftOut);
    if (!line) // longer than any paragraph: over 4 billion units
        return result;
    const Paragraph& all = *std::get<Ref<Paragraph>>(line->stories->body()->blocks.front());
    result.reserve(all.text.size());
    appendPlain(result, all.text, all.objects);
    return result;
}

Result<Transaction> pasteText(const EditContext& context, std::u16string_view text) {
    if (std::optional<Result<Transaction>> result =
            inPlaceOfCells(context, [&](const EditContext& first) { return pasteText(first, text); }))
        return *std::move(result);
    if (text.size() > limits.pastedText)
        return tooLong("the text has", limits.pastedText, "characters");
    Result<std::vector<std::u16string>> made = paragraphsOf(text);
    if (!made)
        return made.error();
    std::vector<std::u16string>& lines = made.value();
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range || text.empty())
        return Transaction{};
    if (lines.size() == 1)
        return replacedBy(context, *range, true,
                          [&](const Ref<RunProps>& /*look*/) {
                              return InlineSlice{std::move(lines.front()), {}, {}};
                          })
            .finish(UndoLabel::Paste);

    Paragraph like;
    like.props = findParagraph(context.document, range->from.block)->props;
    replacedBy(context, *range, true, [&like](const Ref<RunProps>& look) { // only to ask for the look
        like.mark.props = look;
        return InlineSlice{u"x", {}, {}};
    });
    Slice slice;
    slice.openEnd = !lines.back().empty();
    if (!slice.openEnd)
        lines.pop_back();
    std::vector<Block> blocks;
    blocks.reserve(lines.size());
    for (std::u16string& line : lines) {
        Paragraph each = like;
        each.id = {blocks.size() + 1};
        if (!line.empty()) {
            Run run;
            run.end = static_cast<std::uint32_t>(line.size());
            run.props = like.mark.props;
            each.runs.push_back(std::move(run));
        }
        each.text = std::move(line);
        blocks.emplace_back(std::make_shared<const Paragraph>(std::move(each)));
    }
    slice.content.stories = std::make_shared<const StoryMap>(std::vector<Ref<Story>>{
        std::make_shared<const Story>(Story{{1}, StoryKind::Body, BlockList(blocks), {}})});
    slice.content.styles = context.document.styles;
    slice.content.numbering = context.document.numbering;
    slice.content.id = context.document.id;
    return pasteSlice(context, slice);
}

} // namespace de
