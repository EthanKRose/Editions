#include "io/rtf/rtf_words.h"

#include "core/style/list_level.h"
#include "io/rtf/rtf_names.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace de {

using namespace rtf;

namespace {

template <int shift> void colorPart(R& r, N n) {
    const auto part = static_cast<std::uint32_t>(std::clamp(n.value_or(0), 0, 255)) << shift;
    r.colorNow = (r.colorNow.value_or(0) & ~(0xFFU << shift)) | part;
}

void setStyle(R& r, N n) {
    if (r.isIn(Place::Style)) {
        r.style.isCharacter = false;
        r.style.number = n.value_or(0);
    } else {
        r.paragraph().style = n.value_or(0);
    }
}
void setCharacterStyle(R& r, N n) {
    if (r.isIn(Place::Style)) {
        r.style.isCharacter = true;
        r.style.number = n.value_or(0);
    } else {
        r.look().style = n.value_or(0);
    }
}
void otherStyle(R& r, N /*n*/) { // of tables or sections, which say all formatting themselves
    if (r.isIn(Place::Style))
        r.isStyleWanted = false;
}
template <std::optional<int> RtfStyle::* value> void styleNumber(R& r, N n) { r.style.*value = n; }
template <bool RtfStyle::* value> void styleFlag(R& r, N n) { r.style.*value = n.value_or(1) != 0; }

void startDefaults(R& r, N /*n*/) {
    r.enter(Place::Defaults);
    r.look() = r.plain;
}

void startLists(R& r, N /*n*/) {
    r.enter(Place::Nowhere);
    r.isInOverrides = false;
}
void startOverrides(R& r, N /*n*/) {
    r.enter(Place::Nowhere);
    r.isInOverrides = true;
}
void startList(R& r, N /*n*/) {
    r.budget.spend(sizeof(RtfList));
    r.definitions.lists.emplace_back();
}
void startOverride(R& r, N /*n*/) {
    r.budget.spend(sizeof(RtfListOverride));
    r.definitions.overrides.emplace_back();
}
void startLevelOverride(R& r, N /*n*/) {
    if (r.definitions.overrides.empty() || r.definitions.overrides.back().levels.size() > maxListLevel) {
        r.skipGroup();
        return;
    }
    r.budget.spend(sizeof(RtfLevelOverride));
    r.definitions.overrides.back().levels.emplace_back();
}
RtfLevel* levelNow(R& r) {
    if (r.isInOverrides) {
        auto& all = r.definitions.overrides;
        return all.empty() || all.back().levels.empty() ? nullptr : &all.back().levels.back().level;
    }
    auto& all = r.definitions.lists;
    return all.empty() || all.back().levels.empty() ? nullptr : &all.back().levels.back();
}
void startLevel(R& r, N /*n*/) {
    if (r.isInOverrides) {
        if (levelNow(r) != nullptr)
            r.definitions.overrides.back().levels.back().hasFormat = true;
    } else if (!r.definitions.lists.empty() && r.definitions.lists.back().levels.size() <= maxListLevel) {
        r.budget.spend(sizeof(RtfLevel));
        r.definitions.lists.back().levels.emplace_back();
    } else {
        r.skipGroup();
        return;
    }
    if (levelNow(r) == nullptr) {
        r.skipGroup();
        return;
    }
    r.enter(Place::Level);
    r.look() = r.plain;
    r.look().said = {};
    r.paragraph() = {};
}
template <int RtfLevel::* value, int most> void levelNumber(R& r, N n) {
    if (RtfLevel* const level = levelNow(r))
        level->*value = std::clamp(n.value_or(0), 0, most);
}
void levelFormat(R& r, N n) {
    if (std::ranges::find(numberFormats, n.value_or(0), &RtfNumberFormat::number) == numberFormats.end())
        r.tell(LossSeverity::Approximated, LossCode::UnsupportedValue, u"numbers of lists");
    levelNumber<&RtfLevel::format, 255>(r, n);
}
template <bool RtfLevel::* value> void levelFlag(R& r, N n) {
    if (RtfLevel* const level = levelNow(r))
        level->*value = n.value_or(1) != 0;
}
void overrideStart(R& r, N /*n*/) {
    if (r.isInOverrides && levelNow(r) != nullptr)
        r.definitions.overrides.back().levels.back().hasStart = true;
}
void startLevelText(R& r, N /*n*/) {
    if (levelNow(r) == nullptr)
        r.skipGroup();
    else
        r.enter(Place::LevelText);
}
void setListId(R& r, N n) {
    if (r.isInOverrides && !r.definitions.overrides.empty())
        r.definitions.overrides.back().id = n.value_or(0);
    else if (!r.isInOverrides && !r.definitions.lists.empty())
        r.definitions.lists.back().id = n.value_or(0);
}
void setListNumber(R& r, N n) {
    if (r.isIn(Place::Nowhere) && r.isInOverrides && !r.definitions.overrides.empty()) {
        r.definitions.overrides.back().number = n.value_or(0);
        return;
    }
    r.paragraph().said.set(ParagraphField::List);
    r.paragraph().list = n.value_or(0);
}

void startOldList(R& r, N /*n*/) {
    r.enter(Place::OldList);
    r.oldList = {};
    r.hasOldList = false;
}
template <bool isBulleted> void oldListKind(R& r, N /*n*/) {
    r.hasOldList = true;
    r.oldList.isBulleted = isBulleted;
}
template <NumberFormat format> void oldListFormat(R& r, N /*n*/) { r.oldList.format = format; }

} // namespace

void addDefinitionWords(RtfWords& words) {
    words.insert({
        {"fonttbl", enter<Place::Fonts>},
        {"fcharset", [](R& r, N n) { r.definitions.fonts[r.fontNow].charset = n.value_or(0); }},
        {"cpg", [](R& r, N n) { r.definitions.fonts[r.fontNow].codePage = n.value_or(1252); }},
        {"colortbl", enter<Place::Colors>},
        {"red", colorPart<16>},
        {"green", colorPart<8>},
        {"blue", colorPart<0>},
        {"stylesheet", enter<Place::Styles>},
        {"s", setStyle},
        {"cs", setCharacterStyle},
        {"ts", otherStyle},
        {"ds", otherStyle},
        {"sbasedon", styleNumber<&RtfStyle::basedOn>},
        {"snext", styleNumber<&RtfStyle::next>},
        {"slink", styleNumber<&RtfStyle::link>},
        {"spriority", styleNumber<&RtfStyle::priority>},
        {"sqformat", styleFlag<&RtfStyle::isQuick>},
        {"shidden", styleFlag<&RtfStyle::isHidden>},
        {"defchp", startDefaults},
        {"defpap", enter<Place::ParagraphDefaults>},
        {"ls", setListNumber},
        {"listtable", startLists},
        {"listoverridetable", startOverrides},
        {"list", startList},
        {"listoverride", startOverride},
        {"lfolevel", startLevelOverride},
        {"listlevel", startLevel},
        {"listid", setListId},
        {"listoverridestartat", overrideStart},
        {"levelnfc", levelFormat},
        {"leveljc", levelNumber<&RtfLevel::alignment, 2>},
        {"levelfollow", levelNumber<&RtfLevel::suffix, 2>},
        {"levelstartat", levelNumber<&RtfLevel::start, mostStart>},
        {"levellegal", levelFlag<&RtfLevel::isLegal>},
        {"levelnorestart", levelFlag<&RtfLevel::neverRestarts>},
        {"leveltext", startLevelText},
        {"pntext", enter<Place::Label>},
        {"pn", startOldList},
        {"pnlvlblt", oldListKind<true>},
        {"pnlvlbody", oldListKind<false>},
        {"pnlvl", oldListKind<false>},
        {"pndec", oldListFormat<NumberFormat::Decimal>},
        {"pnucltr", oldListFormat<NumberFormat::UpperLetter>},
        {"pnlcltr", oldListFormat<NumberFormat::LowerLetter>},
        {"pnucrm", oldListFormat<NumberFormat::UpperRoman>},
        {"pnlcrm", oldListFormat<NumberFormat::LowerRoman>},
        {"pnord", oldListFormat<NumberFormat::Ordinal>},
        {"pnordt", oldListFormat<NumberFormat::OrdinalText>},
        {"pncard", oldListFormat<NumberFormat::CardinalText>},
        {"pnstart", [](R& r, N n) { r.oldList.start = std::max(n.value_or(1), 0); }},
        {"pnf", [](R& r, N n) { r.oldList.font = r.look().font = n.value_or(0); }},
        {"pntxtb", enter<Place::OldListBefore>},
        {"pntxta", enter<Place::OldListAfter>},
    });
}

} // namespace de
