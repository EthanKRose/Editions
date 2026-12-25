#pragma once

#include "io/docx/prop_element.h"
#include "io/docx/unknown_content.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace de {

// Internal to the .docx importer: readers of single elements that several tables of rules use. Field is the
// member that the element is for.

inline constexpr Emu twip = emuPerTwip;
inline constexpr Emu halfPoint = emuPerPoint / 2;
inline constexpr Emu longest = Emu{22} * 914400; // 22 inches, for indents, spaces and pages (SPEC 8.6)

// All of an element, but for the children that the caller reads. Nothing gives the empty properties.
template <class P>
Ref<P> readProps(const XmlElement& element, PartReading& part, std::span<const ChildRule<P>> rules,
                 std::initializer_list<std::string_view> others = {}) {
    if (!element)
        return emptyOf<P>();
    P result;
    PropElement all(element, part, result.unknown);
    all.children(rules, result, others);
    all.finish();
    return std::make_shared<const P>(std::move(result));
}

// An element such as w:pBdr, whose children are for the same struct.
template <class P, std::span<const ChildRule<P>> (*Rules)()> void readInside(PropElement& element, P& props) {
    element.children(Rules(), props);
}

template <class P, std::optional<bool> P::* Field> void readFlag(PropElement& element, P& props) {
    props.*Field = element.takeOnOff();
}

// Such as <w:sz w:val="22"/>. Unit is what a number without a unit counts.
template <class P, std::optional<Emu> P::* Field, Emu Unit, Emu Least, Emu Most>
void readLength(PropElement& element, P& props) {
    props.*Field = element.takeLength("val", Unit, Least, Most);
}

template <class P, std::optional<std::uint32_t> P::* Field, std::uint32_t Least, std::uint32_t Most>
void readCount(PropElement& element, P& props) {
    if (const auto value = element.takeNumber("val", Least, Most))
        props.*Field = static_cast<std::uint32_t>(*value);
}

template <class P, class T, std::optional<T> P::* Field, const ValueNames<T>& Names>
void readName(PropElement& element, P& props) {
    props.*Field = element.takeName("val", Names);
}

void reportUnknownStyle(PropElement& element, const StyleId& id, StyleKind kind);

// The same for a style that may be missing without a report.
template <class P, std::optional<StyleId> P::* Field> void readId(PropElement& element, P& props) {
    if (const auto id = element.take("val"))
        props.*Field = legalUtf8(*id);
}

// The name of a style, which is kept and reported if there is no such style of this kind.
template <class P, std::optional<StyleId> P::* Field, StyleKind Kind>
void readStyleName(PropElement& element, P& props) {
    const auto id = element.take("val");
    if (!id)
        return;
    const std::string name = legalUtf8(*id);
    reportUnknownStyle(element, name, Kind);
    props.*Field = name;
}

// When something was done: w16du:dateUtc if there is one, otherwise w:date, which is the local time. As the
// file has it, or empty. w:date is kept in any case: a time without it is a new one, which is in UTC.
std::string takeDate(PropElement& element);

std::optional<Border> borderOf(PropElement& element);
template <class P, std::optional<Border> P::* Field> void readBorder(PropElement& element, P& props) {
    props.*Field = borderOf(element);
}

void readShading(PropElement& element, std::optional<Shading>& shading);
template <class P, std::optional<Shading> P::* Field> void readShading(PropElement& element, P& props) {
    readShading(element, props.*Field);
}

} // namespace de
