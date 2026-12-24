#pragma once

#include "io/docx/prop_element.h"
#include "io/docx/unknown_content.h"

#include <optional>
#include <string>

namespace de {

// Internal to the .docx importer: readers of single elements that several tables of rules use. Field is the
// member that the element is for.

inline constexpr Emu twip = emuPerTwip;
inline constexpr Emu halfPoint = emuPerPoint / 2;
inline constexpr Emu longest = Emu{22} * 914400; // 22 inches, for indents, spaces and pages (SPEC 8.6)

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

// The name of a style, which is kept and reported if there is no such style of this kind.
template <class P, std::optional<StyleId> P::* Field, StyleKind Kind>
void readStyleName(PropElement& element, P& props) {
    const auto id = element.take("val");
    if (!id)
        return;
    props.*Field = legalUtf8(*id);
    reportUnknownStyle(element, *(props.*Field), Kind);
}

std::optional<Border> borderOf(PropElement& element);
template <class P, std::optional<Border> P::* Field> void readBorder(PropElement& element, P& props) {
    props.*Field = borderOf(element);
}

void readShading(PropElement& element, std::optional<Shading>& shading);
template <class P, std::optional<Shading> P::* Field> void readShading(PropElement& element, P& props) {
    readShading(element, props.*Field);
}

} // namespace de
