#include "core/commands/fields.h"

#include "core/commands/cell_selection.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/derived/field_instruction.h"
#include "core/text/legal_text.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace de {

Result<Transaction> insertField(const EditContext& context, FieldSpec spec, std::u16string_view saved) {
    if (spec.kind == FieldKind::Toc)
        return Error{ErrorCode::InvalidArgument, "a contents list cannot be inside a line of text", {}};
    const FieldInstruction instruction = parseInstruction(spec.instruction, u"");
    if (instruction.words.empty() && instruction.switches.empty())
        return Error{ErrorCode::InvalidArgument, "a field needs an instruction", {}};
    if (std::optional<Result<Transaction>> result = inPlaceOfCells(
            context, [&](const EditContext& first) { return insertField(first, spec, saved); }))
        return *std::move(result);
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    Field field;
    field.spec = std::move(spec);
    field.spec.instruction = legalText(field.spec.instruction);
    field.spec.target = legalText(field.spec.target);
    field.cached.text = typed(saved);
    const Draft draft = replacedBy(context, *range, true, [&field](const Ref<RunProps>& look) {
        if (const auto length = static_cast<std::uint32_t>(field.cached.text.size()); length > 0) {
            Run run;
            run.end = length;
            run.props = look;
            field.cached.runs = {std::move(run)};
        }
        return InlineSlice{std::u16string(1, objectCharacter), {}, {std::make_shared<const Field>(field)}};
    });
    return draft.finish(UndoLabel::InsertField);
}

} // namespace de
