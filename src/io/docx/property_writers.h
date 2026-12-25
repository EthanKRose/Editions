#pragma once

#include "core/model/properties.h"
#include "io/docx/prop_draft.h"
#include "io/docx/word_names.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace de {

// Internal to the .docx exporter: the other direction of property_readers.h.

template <class T> std::string_view nameOf(T value, const ValueNames<T>& names) {
    return std::ranges::find(names.names, value, &ValueName<T>::value)->name; // there is one for each value
}

// Such as <w:jc w:val="center"/>.
inline void writeValue(PropDraft& around, std::string_view name, std::string_view value) {
    around.add(name).attribute("val", value);
}
void writeOnOff(PropDraft& around, std::string_view name, bool isOn);

template <class P, std::span<const ChildRule<P>> (*Rules)()>
void writeInside(const P& props, PropDraft& around, std::string_view name) {
    around.add(name, &placeIn<Rules>).children(Rules(), props);
}

template <class P, std::optional<bool> P::* Field>
void writeFlag(const P& props, PropDraft& around, std::string_view name) {
    if (const auto& value = props.*Field)
        writeOnOff(around, name, *value);
}

template <class P, std::optional<Emu> P::* Field, Emu Unit>
void writeLength(const P& props, PropDraft& around, std::string_view name) {
    if (const auto& value = props.*Field)
        around.add(name).attribute("val", inUnits(*value, Unit));
}

template <class P, std::optional<std::uint32_t> P::* Field>
void writeCount(const P& props, PropDraft& around, std::string_view name) {
    if (const auto& value = props.*Field)
        around.add(name).attribute("val", std::int64_t{*value});
}

template <class P, class T, std::optional<T> P::* Field, const ValueNames<T>& Names>
void writeName(const P& props, PropDraft& around, std::string_view name) {
    if (const auto& value = props.*Field)
        writeValue(around, name, nameOf(*value, Names));
}

template <class P, std::optional<StyleId> P::* Field>
void writeId(const P& props, PropDraft& around, std::string_view name) {
    if (const auto& value = props.*Field)
        writeValue(around, name, *value);
}

// RRGGBB. An automatic color is left out where that says the same, so that a theme's can be told from it.
std::string hexOf(const Color& color);
void writeBorder(const std::optional<Border>& border, PropDraft& around, std::string_view name);
template <class P, std::optional<Border> P::* Field>
void writeBorder(const P& props, PropDraft& around, std::string_view name) {
    writeBorder(props.*Field, around, name);
}

void writeShading(const std::optional<Shading>& shading, PropDraft& around, std::string_view name);
template <class P, std::optional<Shading> P::* Field>
void writeShading(const P& props, PropDraft& around, std::string_view name) {
    writeShading(props.*Field, around, name);
}

} // namespace de
