#include "io/docx/docx_reading.h"

#include "io/base/unicode.h"
#include "io/docx/part_name.h"

#include <algorithm>

namespace de {

std::u16string_view ThemeFonts::find(std::string_view name) const {
    const Fonts& fonts = name.starts_with("major") ? major : minor;
    if (name == "majorAscii" || name == "majorHAnsi" || name == "minorAscii" || name == "minorHAnsi")
        return fonts.latin;
    if (name == "majorEastAsia" || name == "minorEastAsia")
        return fonts.eastAsia;
    if (name == "majorBidi" || name == "minorBidi")
        return fonts.complex;
    return {};
}

void DocxReading::add(LossSeverity severity, LossCode code, std::string_view detail,
                      std::optional<Position> first) {
    ++reported;
    // A character has four bytes at most, and a report cuts its details anyway.
    report.add(severity, code, toUtf16(detail.substr(0, 4 * LossReport::longestDetail)), first);
}

void DocxReading::checkStop() const {
    if (cancel.stop_requested())
        throw ReadingStopped{cancelledError()};
}

void DocxReading::refuse(const std::string& what, std::uint64_t most) const {
    throw ReadingStopped{tooMany(what, most)};
}

void DocxReading::addDamaged(std::string_view part) {
    add(LossSeverity::Lost, LossCode::DamagedPart, part);
    isPartial = true;
}

std::optional<XmlDocument> DocxReading::xmlOf(const Part& part, std::string_view uri,
                                              std::initializer_list<std::string_view> roots) {
    auto xml = OpcPackage::xmlOf(part, limits, cancel);
    checkStop();
    if (!xml && xml.error().code == ErrorCode::LimitExceeded)
        throw ReadingStopped{xml.error()};
    if (!xml || std::ranges::none_of(roots, [&](auto name) { return xml.value().root().is(uri, name); })) {
        addDamaged(part.entry.name);
        return {};
    }
    return std::move(xml).value();
}

PartReading::PartReading(DocxReading& reading, const Part& part) : document(reading), name(part.entry.name) {
    for (const Relationship& each : document.package.relationships(name))
        if (!relationships.emplace(each.id, &each).second)
            document.add(LossSeverity::Approximated, LossCode::Repeated, "Relationship " + each.id);
    const Part* const list = document.package.find(relationshipsNameOf(name));
    if (list != nullptr && list->isDamaged)
        document.addDamaged(list->entry.name);
}

const Relationship* PartReading::find(std::string_view id) const {
    const auto found = relationships.find(id);
    return found == relationships.end() ? nullptr : found->second;
}

const Part* PartReading::target(const Relationship& relationship) const {
    const auto part = relationship.external ? std::nullopt : resolveTarget(name, relationship.target);
    return part ? document.package.find(*part) : nullptr;
}

} // namespace de
