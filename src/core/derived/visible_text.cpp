#include "core/derived/visible_text.h"

#include "core/base/document_limits.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

bool hides(const Ref<RunProps>& props) { return props && props->hidden.value_or(false); }

// What the text around it is in.
struct Around {
    const Ref<ParagraphProps>& paragraph;
    const TablePlace& place;
    HiddenRuns& hidden;
};

// Reads nothing before `from` or behind `to`: many bookmarks can lie in one long paragraph.
void append(std::u16string& result, const Around& around, const std::u16string& text,
            const std::vector<Run>& runs, const std::vector<InlineObject>& objects, std::uint32_t from,
            std::uint32_t to, std::size_t firstObject, const ShownField& shown) {
    auto object = objects.begin() + static_cast<std::ptrdiff_t>(firstObject);
    std::uint32_t begin = from;
    for (auto run = std::ranges::upper_bound(runs, from, {}, &Run::end); begin < to && run != runs.end();
         ++run) {
        const std::u16string_view untilEnd = std::u16string_view(text).substr(0, std::min(run->end, to));
        const bool isSeen = !(run->marks && run->marks->deleted) &&
                            !around.hidden.isHidden(run->props, around.paragraph, around.place);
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

std::u16string saved(const Field& field, const Around& around, std::size_t depth) {
    std::u16string result;
    const InlineSlice& slice = field.cached;
    append(result, around, slice.text, slice.runs, slice.objects, 0,
           static_cast<std::uint32_t>(slice.text.size()), 0,
           [&around, depth](std::uint32_t /*offset*/, const Field& inner) {
               return depth == 0 ? std::u16string() : saved(inner, around, depth - 1);
           });
    return result;
}

} // namespace

HiddenRuns::HiddenRuns(const Ref<StyleSheet>& styles, const Ref<Numbering>& numbering) {
    if (styles)
        styles_.styles = styles;
    if (numbering)
        styles_.numbering = numbering;
}

bool HiddenRuns::isHidden(const Ref<RunProps>& run, const Ref<ParagraphProps>& paragraph,
                          const TablePlace& place) {
    if (run && run->hidden)
        return *run->hidden; // beats every style
    if (!isAnyStyleHidden_) {
        const StyleSheet& sheet = *styles_.styles;
        isAnyStyleHidden_ =
            hides(sheet.defaultRun) || std::ranges::any_of(sheet.styles, [](const Ref<Style>& style) {
                return style &&
                       (hides(style->run) || std::ranges::any_of(style->parts, hides, &TablePartStyle::run));
            });
    }
    if (!*isAnyStyleHidden_)
        return false;
    Ref<RunProps> named = emptyOf<RunProps>();
    if (run && run->style) {
        Ref<RunProps>& known = named_[*run->style];
        if (!known) {
            RunProps props;
            props.style = run->style;
            known = std::make_shared<const RunProps>(std::move(props));
        }
        named = known;
    }
    return hides(resolver_.run(styles_, paragraph, named, place));
}

std::u16string savedText(const Field& field, const Ref<ParagraphProps>& paragraph, const TablePlace& place,
                         HiddenRuns& hidden) {
    return saved(field, {paragraph, place, hidden}, DocumentLimits().fieldNesting);
}

std::u16string savedText(const Field& field) {
    HiddenRuns hidden;
    return savedText(field, emptyOf<ParagraphProps>(), {}, hidden);
}

void appendVisible(std::u16string& result, const Paragraph& paragraph, const TablePlace& place,
                   HiddenRuns& hidden, std::uint32_t from, std::uint32_t to, std::size_t firstObject,
                   const ShownField& shown) {
    append(result, {paragraph.props, place, hidden}, paragraph.text, paragraph.runs, paragraph.objects, from,
           to, firstObject, shown);
}

} // namespace de
