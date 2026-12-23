#include "core/derived/visible_text.h"

#include "core/base/document_limits.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <variant>
#include <vector>

namespace de {

namespace {

// Reads nothing before `from` or behind `to`: many bookmarks can lie in one long paragraph.
void append(std::u16string& result, const std::u16string& text, const std::vector<Run>& runs,
            const std::vector<InlineObject>& objects, std::uint32_t from, std::uint32_t to,
            std::size_t firstObject, const ShownField& shown) {
    auto object = objects.begin() + static_cast<std::ptrdiff_t>(firstObject);
    std::uint32_t begin = from;
    for (auto run = std::ranges::upper_bound(runs, from, {}, &Run::end); begin < to && run != runs.end();
         ++run) {
        const std::u16string_view untilEnd = std::u16string_view(text).substr(0, std::min(run->end, to));
        const bool isSeen = !(run->marks && run->marks->deleted);
        while (begin < untilEnd.size()) {
            const std::size_t next = std::min(untilEnd.find(objectCharacter, begin), untilEnd.size());
            if (isSeen)
                result += untilEnd.substr(begin, next - begin);
            begin = static_cast<std::uint32_t>(next);
            if (next == untilEnd.size())
                break;
            const auto* field = std::get_if<Ref<Field>>(&*object++);
            if (field && isSeen)
                result += shown(begin, **field);
            ++begin;
        }
    }
}

std::u16string savedText(const Field& field, std::size_t depth) {
    std::u16string result;
    const InlineSlice& saved = field.cached;
    append(result, saved.text, saved.runs, saved.objects, 0, static_cast<std::uint32_t>(saved.text.size()), 0,
           [depth](std::uint32_t /*offset*/, const Field& inner) {
               return depth == 0 ? std::u16string() : savedText(inner, depth - 1);
           });
    return result;
}

} // namespace

std::u16string savedText(const Field& field) { return savedText(field, DocumentLimits().fieldNesting); }

void appendVisible(std::u16string& result, const Paragraph& paragraph, std::uint32_t from, std::uint32_t to,
                   std::size_t firstObject, const ShownField& shown) {
    append(result, paragraph.text, paragraph.runs, paragraph.objects, from, to, firstObject, shown);
}

} // namespace de
