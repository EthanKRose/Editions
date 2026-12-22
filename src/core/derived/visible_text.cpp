#include "core/derived/visible_text.h"

#include "core/base/document_limits.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <variant>
#include <vector>

namespace de {

namespace {

void append(std::u16string& result, const std::u16string& text, const std::vector<Run>& runs,
            const std::vector<InlineObject>& objects, std::uint32_t from, std::uint32_t to,
            const ShownField& shown) {
    auto object = objects.begin();
    std::uint32_t begin = 0;
    for (const Run& run : runs) {
        if (begin >= to)
            return;
        const bool isSeen = run.end > from && !(run.marks && run.marks->deleted);
        for (std::uint32_t i = begin; i < run.end;) {
            const std::size_t found = objects.empty() ? std::u16string::npos : text.find(objectCharacter, i);
            const auto next = static_cast<std::uint32_t>(std::min<std::size_t>(found, run.end));
            if (const std::uint32_t start = std::max(i, from), end = std::min(next, to);
                isSeen && start < end)
                result += std::u16string_view(text).substr(start, end - start);
            i = next;
            if (next == run.end)
                break;
            const auto* field = std::get_if<Ref<Field>>(&*object++);
            if (field && isSeen && next >= from && next < to)
                result += shown(next, **field);
            ++i;
        }
        begin = run.end;
    }
}

std::u16string savedText(const Field& field, std::size_t depth) {
    std::u16string result;
    const InlineSlice& saved = field.cached;
    append(result, saved.text, saved.runs, saved.objects, 0, static_cast<std::uint32_t>(saved.text.size()),
           [depth](std::uint32_t /*offset*/, const Field& inner) {
               return depth == 0 ? std::u16string() : savedText(inner, depth - 1);
           });
    return result;
}

} // namespace

std::u16string savedText(const Field& field) { return savedText(field, DocumentLimits().fieldNesting); }

void appendVisible(std::u16string& result, const Paragraph& paragraph, std::uint32_t from, std::uint32_t to,
                   const ShownField& shown) {
    append(result, paragraph.text, paragraph.runs, paragraph.objects, from, to, shown);
}

} // namespace de
