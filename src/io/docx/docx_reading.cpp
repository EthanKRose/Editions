#include "io/docx/docx_reading.h"

#include "io/base/unicode.h"
#include "io/docx/part_name.h"

#include <algorithm>

namespace de {

void DocxReading::add(LossSeverity severity, LossCode code, std::string_view detail,
                      std::optional<Position> first) {
    ++reported;
    // A character has four bytes at most, and a report cuts its details anyway.
    const std::size_t before = report.items.size();
    report.add(severity, code, toUtf16(detail.substr(0, 4 * LossReport::longestDetail)), first);
    if (report.items.size() != before) // which a report limits by itself
        countKept(2 * report.items.back().detail.size());
}

void DocxReading::countKept(std::size_t bytes) {
    if (bytes > limits.keptBytes - std::min(kept, limits.keptBytes))
        throw ReadingStopped(tooLarge("kept content", limits.keptBytes));
    kept += bytes;
}

void DocxReading::checkStop() const {
    if (cancel.stop_requested())
        throw ReadingStopped(cancelledError());
}

void DocxReading::refuse(const std::string& what, std::uint64_t most) const {
    throw ReadingStopped(tooMany(what, most));
}

BlockId DocxReading::newBlock() {
    if (lastBlock.value >= limits.document.blocks)
        refuse("blocks", limits.document.blocks);
    return {++lastBlock.value};
}

void DocxReading::countInline() {
    if (++inlines > limits.document.inlines)
        refuse("runs, objects and changes", limits.document.inlines);
}

void DocxReading::addDamaged(std::string_view part) {
    if (damaged.emplace(part).second)
        add(LossSeverity::Lost, LossCode::DamagedPart, part);
}

void DocxReading::addUnreadDamage() {
    for (const auto& [key, part] : package.parts())
        if (part.isDamaged && !damaged.contains(part.entry.name))
            add(LossSeverity::Preserved, LossCode::DamagedPart, part.entry.name);
}

std::optional<XmlDocument> DocxReading::xmlOf(const Part& part, std::string_view uri,
                                              std::initializer_list<std::string_view> roots) {
    auto xml = OpcPackage::xmlOf(part, limits, cancel);
    checkStop();
    if (!xml && xml.error().code == ErrorCode::LimitExceeded)
        throw ReadingStopped(xml.error());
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
