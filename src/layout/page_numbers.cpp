#include "layout/page_numbers.h"

#include "core/derived/field_instruction.h"
#include "core/derived/number_text.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace de {

namespace {

// A field that depends on pages.
struct PageField {
    BlockId paragraph;
    std::uint32_t offset = 0;
    const Field* field = nullptr;
    // Of the instruction:
    bool isSupported = true;            // else it shows its saved result
    std::optional<NumberFormat> format; // else that of the section
    bool isLowerCase = false;
    std::u16string target; // of a PageRef, the name of a bookmark

    std::u16string textOf(std::uint32_t number, std::optional<NumberFormat> usual) const {
        std::u16string result = numberText(number, format.value_or(usual.value_or(NumberFormat::Decimal)));
        if (isLowerCase)
            std::ranges::transform(result, result.begin(), lowerCase);
        return result;
    }
};

// As for a Seq in core: the case of the first letter says which letters it means.
void readFormat(PageField& use, std::u16string_view name) {
    const bool isUpper = !name.empty() && name.front() >= u'A' && name.front() <= u'Z';
    const auto is = [name](std::u16string_view known) { return equalIgnoringCase(name, known); };
    using enum NumberFormat;
    if (is(u"mergeformat") || is(u"charformat"))
        return; // how it looks, which the runs of the saved result say
    use.isLowerCase = is(u"cardtext") || is(u"ordtext");
    if (is(u"arabic"))
        use.format = Decimal;
    else if (is(u"alphabetic"))
        use.format = isUpper ? UpperLetter : LowerLetter;
    else if (is(u"roman"))
        use.format = isUpper ? UpperRoman : LowerRoman;
    else if (is(u"ordinal"))
        use.format = Ordinal;
    else if (is(u"cardtext"))
        use.format = CardinalText;
    else if (is(u"ordtext"))
        use.format = OrdinalText;
    else
        use.isSupported = false;
}

PageField read(const Paragraph& paragraph, std::uint32_t offset, const Field& field) {
    PageField result;
    result.paragraph = paragraph.id;
    result.offset = offset;
    result.field = &field;
    const FieldInstruction instruction = parseInstruction(field.spec.instruction, u"*#");
    for (const FieldSwitch& each : instruction.switches) {
        if (each.letter == u'*' && each.value)
            readFormat(result, *each.value);
        else if (each.letter != u'*' && !(each.letter == u'h' && field.spec.kind == FieldKind::PageRef))
            result.isSupported = false;
    }
    result.isSupported = result.isSupported && !field.spec.locked;
    if (field.spec.kind == FieldKind::PageRef)
        result.target = !field.spec.target.empty()     ? field.spec.target
                        : instruction.words.size() > 1 ? instruction.words[1]
                                                       : std::u16string();
    return result;
}

// Those of these leaves, in their order. As in core, a deleted one has no value.
template <class Visit> void eachPageField(const Leaves& leaves, const Visit& visit) {
    for (const Leaf& leaf : leaves.all) {
        if (!leaf.hasFields)
            continue;
        const Paragraph& paragraph = **leaf.paragraph;
        auto object = paragraph.objects.begin();
        for (std::size_t at = paragraph.text.find(u'\uFFFC'); at != std::u16string::npos;
             at = paragraph.text.find(u'\uFFFC', at + 1), ++object) {
            const auto* field = std::get_if<Ref<Field>>(&*object);
            if (!field ||
                ((*field)->spec.kind != FieldKind::Page && (*field)->spec.kind != FieldKind::NumPages &&
                 (*field)->spec.kind != FieldKind::PageRef))
                continue;
            const auto run = std::ranges::upper_bound(paragraph.runs, at, {}, &Run::end);
            if (!run->marks || !run->marks->deleted)
                visit(paragraph, static_cast<std::uint32_t>(at), **field);
        }
    }
}

} // namespace

void addPageNumbers(DerivedData& derived, const Leaves& leaves, std::uint32_t number, NumberFormat format) {
    eachPageField(leaves, [&](const Paragraph& paragraph, std::uint32_t offset, const Field& field) {
        if (field.spec.kind != FieldKind::Page)
            return;
        if (const PageField use = read(paragraph, offset, field); use.isSupported)
            derived.pageValues[{paragraph.id, offset}] = {use.textOf(number, format), false};
    });
}

bool showsPageNumber(const Leaves& leaves) {
    bool result = false;
    eachPageField(leaves, [&](const Paragraph&, std::uint32_t, const Field& field) {
        result = result || field.spec.kind == FieldKind::Page;
    });
    return result;
}

} // namespace de
