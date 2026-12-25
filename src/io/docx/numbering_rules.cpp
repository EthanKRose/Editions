#include "core/style/list_level.h"
#include "io/base/unicode.h"
#include "io/docx/prop_writing.h"
#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"
#include "io/docx/property_writers.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>

namespace de {

namespace {

using LevelRule = ChildRule<NumberingLevel>;
using AbstractRule = ChildRule<AbstractNumbering>;
using InstanceRule = ChildRule<NumberingInstance>;
using OverrideRule = ChildRule<LevelOverride>;
using NumberingRule = ChildRule<Numbering>;

void addRepeated(PropElement& element, std::uint32_t id) {
    element.part().document.add(LossSeverity::Approximated, LossCode::Repeated,
                                std::string(element.element().name()) + " " + std::to_string(id));
    element.handOver();
}

// ---- Levels ----

void readStart(PropElement& element, NumberingLevel& level) {
    if (const auto value = element.takeNumber("val", 0, INT32_MAX))
        level.start = static_cast<std::uint32_t>(*value);
}
void readFormat(PropElement& element, NumberingLevel& level) {
    level.format = element.takeName("val", numberFormatNames).value_or(NumberFormat::Decimal);
}
void readLegal(PropElement& element, NumberingLevel& level) {
    level.legal = element.takeOnOff().value_or(false);
}
void readSuffix(PropElement& element, NumberingLevel& level) {
    level.suffix = element.takeName("val", labelSuffixNames).value_or(LabelSuffix::Tab);
}
void readLabel(PropElement& element, NumberingLevel& level) {
    level.text = element.takeText("val").value_or(u"");
}
void readAlignment(PropElement& element, NumberingLevel& level) {
    level.alignment = element.takeName("val", alignmentNames).value_or(Alignment::Start);
}
void readParagraph(PropElement& element, NumberingLevel& level) {
    level.paragraph = readParagraphProps(element.handOver(), element.part());
}
void readRun(PropElement& element, NumberingLevel& level) {
    level.run = readRunProps(element.handOver(), element.part());
}

void writeStart(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    around.add(name).attribute("val", std::int64_t{level.start});
}
void writeFormat(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    writeValue(around, name, nameOf(level.format, numberFormatNames));
}
void writeLegal(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    if (level.legal)
        writeOnOff(around, name, true);
}
void writeSuffix(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    if (level.suffix != LabelSuffix::Tab)
        writeValue(around, name, nameOf(level.suffix, labelSuffixNames));
}
void writeLabel(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    writeValue(around, name, toUtf8(level.text));
}
void writeAlignment(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    writeValue(around, name, nameOf(level.alignment, alignmentNames));
}
void writeParagraph(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    around.addProps<ParagraphProps, &paragraphRules>(name, *level.paragraph);
}
void writeRun(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    around.addProps<RunProps, &runRules>(name, *level.run);
}

constexpr std::array rulesOfLevel{
    LevelRule{"start", {&readStart, &writeStart}},
    LevelRule{"numFmt", {&readFormat, &writeFormat}},
    LevelRule{"lvlRestart",
              {&readCount<NumberingLevel, &NumberingLevel::restartAfter, 0, maxListLevel + 1>,
               &writeCount<NumberingLevel, &NumberingLevel::restartAfter>}},
    LevelRule{"pStyle",
              {&readId<NumberingLevel, &NumberingLevel::paragraphStyle>,
               &writeId<NumberingLevel, &NumberingLevel::paragraphStyle>}},
    LevelRule{"isLgl", {&readLegal, &writeLegal}},
    LevelRule{"suff", {&readSuffix, &writeSuffix}},
    LevelRule{"lvlText", {&readLabel, &writeLabel}},
    LevelRule{"lvlPicBulletId", {}, false, true},
    LevelRule{"legacy"},
    LevelRule{"lvlJc", {&readAlignment, &writeAlignment}},
    LevelRule{"pPr", {&readParagraph, &writeParagraph}},
    LevelRule{"rPr", {&readRun, &writeRun}}};

// The number of the level that the element is for. Nothing if there is no such level.
std::optional<std::uint32_t> levelOf(const PropElement& element) {
    const auto level = idOf(element.peek("ilvl"));
    return level && *level <= maxListLevel ? level : std::nullopt;
}

NumberingLevel readLevel(const XmlElement& element, PartReading& part, std::uint32_t number) {
    NumberingLevel level;
    level.start = 0; // if nothing says it (ECMA-376 part 1, 17.9.25)
    level.level = number;
    PropElement all(element, part, level.unknown);
    all.take("ilvl");
    all.children(levelRules(), level);
    all.finish();
    return level;
}

// ---- Definitions ----

void readLevelOf(PropElement& element, AbstractNumbering& definition) {
    const auto number = levelOf(element);
    if (!number)
        element.keep();
    else if (std::ranges::find(definition.levels, *number, &NumberingLevel::level) != definition.levels.end())
        addRepeated(element, *number);
    else
        definition.levels.push_back(readLevel(element.handOver(), element.part(), *number));
}

void writeLevel(const NumberingLevel& level, PropDraft& around, std::string_view name) {
    PropDraft& element = around.add(name, &placeIn<&levelRules>);
    element.attribute("ilvl", std::int64_t{level.level});
    element.writing().fill<NumberingLevel, &levelRules>(element, level);
}
void writeLevels(const AbstractNumbering& definition, PropDraft& around, std::string_view name) {
    for (const NumberingLevel& level : definition.levels)
        writeLevel(level, around, name);
}

constexpr std::array rulesOfAbstract{
    AbstractRule{"nsid"},
    AbstractRule{"multiLevelType"},
    AbstractRule{"tmpl"},
    AbstractRule{"name"},
    AbstractRule{"styleLink",
                 {&readId<AbstractNumbering, &AbstractNumbering::styleLink>,
                  &writeId<AbstractNumbering, &AbstractNumbering::styleLink>}},
    AbstractRule{"numStyleLink",
                 {&readId<AbstractNumbering, &AbstractNumbering::numStyleLink>,
                  &writeId<AbstractNumbering, &AbstractNumbering::numStyleLink>}},
    AbstractRule{"lvl", {&readLevelOf, &writeLevels}, true}};

// ---- Lists ----

void readStartOverride(PropElement& element, LevelOverride& changed) {
    if (const auto value = element.takeNumber("val", 0, INT32_MAX))
        changed.start = static_cast<std::uint32_t>(*value);
}
void readDefinition(PropElement& element, LevelOverride& changed) {
    changed.definition = readLevel(element.handOver(), element.part(), changed.level);
}

void writeStartOverride(const LevelOverride& changed, PropDraft& around, std::string_view name) {
    if (changed.start)
        around.add(name).attribute("val", std::int64_t{*changed.start});
}
void writeDefinition(const LevelOverride& changed, PropDraft& around, std::string_view name) {
    if (changed.definition)
        writeLevel(*changed.definition, around, name);
}

constexpr std::array rulesOfOverride{OverrideRule{"startOverride", {&readStartOverride, &writeStartOverride}},
                                     OverrideRule{"lvl", {&readDefinition, &writeDefinition}}};

void readAbstractId(PropElement& element, NumberingInstance& /*list*/) { element.take("val"); }

void readOverride(PropElement& element, NumberingInstance& list) {
    const auto number = levelOf(element);
    if (!number) {
        element.keep();
        return;
    }
    if (std::ranges::find(list.overrides, *number, &LevelOverride::level) != list.overrides.end()) {
        addRepeated(element, *number);
        return;
    }
    LevelOverride changed;
    changed.level = *number;
    PropElement all(element.handOver(), element.part(), changed.unknown);
    all.take("ilvl");
    all.children(levelOverrideRules(), changed);
    all.finish();
    list.overrides.push_back(std::move(changed));
}

void writeAbstractId(const NumberingInstance& list, PropDraft& around, std::string_view name) {
    around.add(name).attribute("val", static_cast<std::int64_t>(list.abstractId.value));
}
void writeOverrides(const NumberingInstance& list, PropDraft& around, std::string_view name) {
    for (const LevelOverride& each : list.overrides) {
        PropDraft& element = around.add(name, &placeIn<&levelOverrideRules>);
        element.attribute("ilvl", std::int64_t{each.level});
        element.writing().fill<LevelOverride, &levelOverrideRules>(element, each);
    }
}

constexpr std::array rulesOfInstance{
    InstanceRule{"abstractNumId", {&readAbstractId, &writeAbstractId}}, // readInstance()
    InstanceRule{"lvlOverride", {&readOverride, &writeOverrides}, true}};

std::optional<std::uint32_t> abstractOf(const XmlElement& list) {
    const XmlElement id = list.child(wordUri, "abstractNumId");
    return id ? idOf(id.attribute(wordUri, "val")) : std::nullopt;
}

// ---- The part ----

std::optional<std::uint32_t> idOfAbstract(const XmlElement& element) {
    return idOf(element.attribute(wordUri, "abstractNumId"));
}
std::optional<std::uint32_t> idOfList(const XmlElement& element) {
    const auto id = idOf(element.attribute(wordUri, "numId"));
    return id == 0U ? std::nullopt : id; // 0 is "no list"
}

using Ids = std::unordered_set<std::uint32_t>;

void readAbstract(PropElement& element, Numbering& numbering, Ids& seen) {
    const auto id = idOfAbstract(element.element());
    if (!id) {
        element.keep();
        return;
    }
    if (!seen.insert(*id).second) {
        addRepeated(element, *id);
        return;
    }
    AbstractNumbering definition;
    definition.id = {*id};
    PropElement all(element.handOver(), element.part(), definition.unknown);
    all.take("abstractNumId");
    all.children(abstractRules(), definition);
    all.finish();
    numbering.abstracts.push_back(std::move(definition));
}

void readInstance(PropElement& element, Numbering& numbering, Ids& seen) {
    const auto id = idOfList(element.element());
    if (!id) {
        element.keep();
        return;
    }
    if (!element.part().document.lists.contains({*id})) {
        element.part().document.add(LossSeverity::Approximated, LossCode::MissingTarget,
                                    std::string(element.element().name()) + " " + std::to_string(*id));
        element.keep();
        return;
    }
    if (!seen.insert(*id).second) {
        addRepeated(element, *id);
        return;
    }
    NumberingInstance list;
    list.id = {*id};
    list.abstractId = {abstractOf(element.element()).value_or(0)};
    PropElement all(element.handOver(), element.part(), list.unknown);
    all.take("numId");
    all.children(instanceRules(), list);
    all.finish();
    numbering.instances.push_back(std::move(list));
}

void writeAbstracts(const Numbering& numbering, PropDraft& around, std::string_view name) {
    for (const AbstractNumbering& each : numbering.abstracts) {
        PropDraft& element = around.add(name, &placeIn<&abstractRules>);
        element.attribute("abstractNumId", static_cast<std::int64_t>(each.id.value));
        element.writing().fill<AbstractNumbering, &abstractRules>(element, each);
    }
}
void writeInstances(const Numbering& numbering, PropDraft& around, std::string_view name) {
    for (const NumberingInstance& each : numbering.instances) {
        PropDraft& element = around.add(name, &placeIn<&instanceRules>);
        element.attribute("numId", static_cast<std::int64_t>(each.id.value));
        element.writing().fill<NumberingInstance, &instanceRules>(element, each);
    }
}

constexpr std::array rulesOfNumbering{
    NumberingRule{"numPicBullet", {}, true},
    NumberingRule{"abstractNum", {nullptr, &writeAbstracts}, true}, // readNumbering()
    NumberingRule{"num", {nullptr, &writeInstances}, true}, NumberingRule{"numIdMacAtCleanup"}};

} // namespace

std::span<const LevelRule> levelRules() { return rulesOfLevel; }
std::span<const AbstractRule> abstractRules() { return rulesOfAbstract; }
std::span<const InstanceRule> instanceRules() { return rulesOfInstance; }
std::span<const OverrideRule> levelOverrideRules() { return rulesOfOverride; }
std::span<const NumberingRule> numberingRules() { return rulesOfNumbering; }

Numbering readNumbering(const XmlElement& root, PartReading& part) {
    DocxReading& document = part.document;
    // Levels may name lists, so it must be known first which ones there are.
    Ids abstracts;
    for (XmlElement child = root.firstChild(); child; child = child.next())
        if (const auto id = child.is(wordUri, "abstractNum") ? idOfAbstract(child) : std::nullopt)
            abstracts.insert(*id);
    for (XmlElement child = root.firstChild(); child; child = child.next()) {
        const auto id = child.is(wordUri, "num") ? idOfList(child) : std::nullopt;
        const auto abstract = id ? abstractOf(child) : std::nullopt;
        if (abstract && abstracts.contains(*abstract))
            document.lists.insert({*id});
    }

    Numbering numbering;
    PropElement all(root, part, numbering.unknown);
    all.children(numberingRules(), numbering, {"abstractNum", "num"});
    all.finish();
    Ids seenAbstracts, seenLists;
    for (XmlElement child = root.firstChild(); child; child = child.next()) {
        document.checkStop();
        PropElement element(child, part, numbering.unknown);
        if (child.is(wordUri, "abstractNum"))
            readAbstract(element, numbering, seenAbstracts);
        else if (child.is(wordUri, "num"))
            readInstance(element, numbering, seenLists);
    }
    return numbering;
}

} // namespace de
