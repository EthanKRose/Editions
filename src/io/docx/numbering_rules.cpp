#include "core/style/list_level.h"
#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"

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

constexpr std::array rulesOfLevel{
    LevelRule{"start", &readStart},
    LevelRule{"numFmt", &readFormat},
    LevelRule{"lvlRestart", &readCount<NumberingLevel, &NumberingLevel::restartAfter, 0, maxListLevel + 1>},
    LevelRule{"pStyle", &readId<NumberingLevel, &NumberingLevel::paragraphStyle>},
    LevelRule{"isLgl", &readLegal},
    LevelRule{"suff", &readSuffix},
    LevelRule{"lvlText", &readLabel},
    LevelRule{"lvlPicBulletId", nullptr, false, true},
    LevelRule{"legacy"},
    LevelRule{"lvlJc", &readAlignment},
    LevelRule{"pPr", &readParagraph},
    LevelRule{"rPr", &readRun}};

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

constexpr std::array rulesOfAbstract{
    AbstractRule{"nsid"},
    AbstractRule{"multiLevelType"},
    AbstractRule{"tmpl"},
    AbstractRule{"name"},
    AbstractRule{"styleLink", &readId<AbstractNumbering, &AbstractNumbering::styleLink>},
    AbstractRule{"numStyleLink", &readId<AbstractNumbering, &AbstractNumbering::numStyleLink>},
    AbstractRule{"lvl", &readLevelOf, true}};

// ---- Lists ----

void readStartOverride(PropElement& element, LevelOverride& changed) {
    if (const auto value = element.takeNumber("val", 0, INT32_MAX))
        changed.start = static_cast<std::uint32_t>(*value);
}
void readDefinition(PropElement& element, LevelOverride& changed) {
    changed.definition = readLevel(element.handOver(), element.part(), changed.level);
}

constexpr std::array rulesOfOverride{OverrideRule{"startOverride", &readStartOverride},
                                     OverrideRule{"lvl", &readDefinition}};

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

constexpr std::array rulesOfInstance{InstanceRule{"abstractNumId", &readAbstractId}, // readInstance()
                                     InstanceRule{"lvlOverride", &readOverride, true}};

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

constexpr std::array rulesOfNumbering{NumberingRule{"numPicBullet", nullptr, true},
                                      NumberingRule{"abstractNum", nullptr, true}, // readNumbering()
                                      NumberingRule{"num", nullptr, true},
                                      NumberingRule{"numIdMacAtCleanup"}};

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
