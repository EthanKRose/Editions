#include "io/docx/field_code.h"

#include "core/derived/field_instruction.h"
#include "io/base/unicode.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace de {

namespace {

struct KnownField {
    std::u16string_view name;
    FieldKind kind;
    std::u16string_view withValue; // the switches that have one
    bool hasTarget = false;
};
constexpr std::array knownFields{KnownField{u"page", FieldKind::Page, u"*#"},
                                 KnownField{u"numpages", FieldKind::NumPages, u"*#"},
                                 KnownField{u"pageref", FieldKind::PageRef, u"*#", true},
                                 KnownField{u"ref", FieldKind::Ref, u"d*#", true},
                                 KnownField{u"seq", FieldKind::Seq, u"rs*#", true},
                                 KnownField{u"toc", FieldKind::Toc, u"abcdflnopst"}};

std::u16string nameOf(std::u16string_view instruction) {
    const FieldInstruction read = parseInstruction(instruction, u"");
    return read.words.empty() ? std::u16string() : foldedName(read.words.front());
}

} // namespace

FieldSpec specOf(std::u16string_view instruction) {
    FieldSpec result;
    result.instruction = instruction;
    const auto known = std::ranges::find(knownFields, nameOf(instruction), &KnownField::name);
    if (known == knownFields.end())
        return result;
    result.kind = known->kind;
    if (known->hasTarget) {
        const FieldInstruction read = parseInstruction(instruction, known->withValue);
        if (read.words.size() > 1)
            result.target = read.words[1];
    }
    return result;
}

void enterDocument(Link& link) {
    if (!link.url.starts_with(u'#') || !link.anchor.empty())
        return;
    link.anchor = link.url.substr(1);
    link.url.clear();
}

std::optional<Link> linkOf(std::u16string_view instruction) {
    if (nameOf(instruction) != u"hyperlink")
        return {};
    const FieldInstruction read = parseInstruction(instruction, u"lot*");
    Link link;
    if (read.words.size() > 2)
        return {};
    if (read.words.size() == 2)
        link.url = read.words[1];
    std::string frame;
    for (const FieldSwitch& each : read.switches) {
        const std::u16string value = each.value.value_or(std::u16string());
        if (each.letter == u'l')
            link.anchor = value;
        else if (each.letter == u'o')
            link.tooltip = value;
        else if (each.letter == u't')
            frame = toUtf8(value);
        else if (each.letter == u'n') // in a new window
            frame = "_blank";
        else if (each.letter != u'h' && each.letter != u'*') // which say nothing about a link
            return {};
    }
    enterDocument(link);
    if (!frame.empty())
        link.unknown.attributes.push_back({"", "w:tgtFrame", std::move(frame), std::string(wordUri)});
    return link;
}

} // namespace de
