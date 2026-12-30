// The part of RtfDefinitions that makes the styles and lists of the document.
#include "core/derived/field_instruction.h"
#include "core/style/list_level.h"
#include "core/style/overlay.h"
#include "core/text/legal_text.h"
#include "io/base/unicode.h"
#include "io/rtf/rtf_definitions.h"
#include "io/rtf/rtf_names.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string_view>

namespace de {

namespace {

using LookField = RtfLook::Field;

constexpr std::size_t mostStyles = 64; // that are based on one another
constexpr std::uint32_t levelCount = maxListLevel + 1;

template <class T> Ref<T> share(T value) { return std::make_shared<const T>(std::move(value)); }

StyleId idFor(std::u16string_view name) {
    std::u16string result;
    for (const char16_t each : name)
        if (each > u' ' && each != u',' && each != u';')
            result += each;
    return result.empty() ? "Style" : toUtf8(result);
}

} // namespace

void RtfDefinitions::build(const RtfLook& plain) {
    nameStyles();
    buildNumbering();
    buildDefaults(plain);
    buildStyles();
    document_.numbering = share(numbering_);
    document_.styles = share(sheet_);
    normal_ = lookIn(document_, std::nullopt);
}

// ---- Lists -----------------------------------------------------------------------------------------------

NumberingLevel RtfDefinitions::levelOf(const RtfLevel& said, std::uint32_t index) const {
    NumberingLevel result;
    result.level = index;
    const auto format = std::ranges::find(numberFormats, said.format, &RtfNumberFormat::number);
    result.format = format == numberFormats.end() ? NumberFormat::Decimal : format->format;
    const std::size_t length = said.text.empty() ? 0 : std::size_t{said.text.front()};
    for (const char16_t each : said.text.substr(said.text.empty() ? 0 : 1, length)) {
        if (each < levelCount)
            result.text += {u'%', static_cast<char16_t>(u'1' + each)};
        else
            result.text += each;
    }
    result.text = legalText(result.text);
    result.start = static_cast<std::uint32_t>(said.start);
    if (said.neverRestarts)
        result.restartAfter = 0U;
    result.legal = said.isLegal;
    result.suffix = said.suffix == 1   ? LabelSuffix::Space
                    : said.suffix == 2 ? LabelSuffix::Nothing
                                       : LabelSuffix::Tab;
    result.alignment = said.alignment == 1   ? Alignment::Center
                       : said.alignment == 2 ? Alignment::End
                                             : Alignment::Start;
    if (const auto style = known_.find({false, said.paragraph.style});
        said.paragraph.style != 0 && style != known_.end())
        result.paragraphStyle = style->second.id;
    result.paragraph = share(paragraphOf(said.paragraph, false, {}));
    result.run = share(runOf(said.look, false));
    budget_.spend(sizeof(result) + result.text.size() * 2 + bytesOf(*result.paragraph) +
                  bytesOf(*result.run));
    return result;
}

void RtfDefinitions::buildNumbering() {
    std::map<int, std::size_t> places; // in `lists`
    std::vector<AbstractNumId> definitions;
    for (const RtfList& each : lists) {
        AbstractNumbering made;
        made.id = {++lastDefinition_};
        budget_.spend(sizeof(made));
        for (const RtfLevel& level : each.levels)
            made.levels.push_back(levelOf(level, static_cast<std::uint32_t>(made.levels.size())));
        places.try_emplace(each.id, definitions.size());
        definitions.push_back(made.id);
        numbering_.abstracts.push_back(std::move(made));
    }
    const std::size_t firstDefinition = numbering_.abstracts.size() - definitions.size();
    for (const RtfListOverride& each : overrides) {
        const auto place = places.find(each.id);
        if (place == places.end() || each.number <= 0 || lists_.contains(each.number))
            continue;
        const AbstractNumbering& definition = numbering_.abstracts[firstDefinition + place->second];
        NumberingInstance made{{++lastList_}, definition.id, {}};
        budget_.spend(sizeof(made) + levelCount * sizeof(Ref<ParagraphProps>) +
                      each.levels.size() * sizeof(LevelOverride));
        std::vector<Ref<ParagraphProps>>& levels = levels_[made.id.value];
        for (const NumberingLevel& level : definition.levels)
            levels.push_back(level.paragraph);
        for (std::uint32_t i = 0; i < each.levels.size(); ++i) {
            const RtfLevelOverride& said = each.levels[i];
            if (!said.hasStart && !said.hasFormat)
                continue;
            LevelOverride change;
            change.level = i;
            if (said.hasStart)
                change.start = static_cast<std::uint32_t>(said.level.start);
            if (said.hasFormat) {
                change.definition = levelOf(said.level, i);
                if (i < levels.size())
                    levels[i] = change.definition->paragraph;
            }
            made.overrides.push_back(std::move(change));
        }
        lists_.emplace(each.number, made.id);
        numbering_.instances.push_back(std::move(made));
    }
}

NumId RtfDefinitions::addOldList(const RtfOldList& list) {
    NumberingLevel level;
    level.format = list.isBulleted ? NumberFormat::Bullet : list.format;
    level.text = legalText(list.before + (list.isBulleted ? u"" : u"%1") + list.after);
    level.start = static_cast<std::uint32_t>(list.start);
    if (list.font) {
        RtfLook look;
        look.font = *list.font;
        look.said.set(LookField::Font);
        level.run = share(runOf(look, false));
    }
    // The numbering is copied for the document.
    budget_.spend(
        2 * (sizeof(AbstractNumbering) + sizeof(NumberingInstance) + sizeof(level) + level.text.size() * 2) +
        bytesOf(*level.run));
    AbstractNumbering made;
    made.id = {++lastDefinition_};
    made.levels.push_back(std::move(level));
    numbering_.instances.push_back({{++lastList_}, made.id, {}});
    numbering_.abstracts.push_back(std::move(made));
    return {lastList_};
}

// ---- Styles ----------------------------------------------------------------------------------------------

void RtfDefinitions::nameStyles() {
    // By kind and name in lower case.
    std::map<std::pair<bool, std::u16string>, StyleId> names;
    std::set<StyleId, std::less<>> taken;
    std::map<StyleId, int> counts; // of new IDs by what they begin with
    StyleId standard = "Normal";
    for (const Ref<Style>& each : sheet_.styles) {
        taken.insert(each->id);
        if (each->kind == StyleKind::Paragraph && each->isDefault)
            standard = each->id;
        if (each->kind == StyleKind::Paragraph || each->kind == StyleKind::Character)
            names.try_emplace({each->kind == StyleKind::Character, foldedName(each->name)}, each->id);
    }
    std::set<StyleId, std::less<>> met; // in the file
    std::vector<RtfStyle> unique;
    for (RtfStyle& each : styles) {
        if (known_.contains({each.isCharacter, each.number}))
            continue;
        budget_.spend(sizeof(Style) + sizeof(Known));
        const auto same = names.find({each.isCharacter, foldedName(each.name)});
        Known known;
        if (!each.isCharacter && each.number == 0)
            known.id = standard;
        else if (same != names.end())
            known.id = same->second;
        const bool isOld = !known.id.empty() && !met.contains(known.id);
        if (!isOld) {
            const StyleId base = idFor(each.name);
            known.id = base;
            while (taken.contains(known.id))
                known.id = base + std::to_string(++counts[base]);
            taken.insert(known.id);
        }
        known.isKept = keepsStyles_ && isOld && places_.contains(known.id);
        met.insert(known.id);
        known_.emplace(std::pair{each.isCharacter, each.number}, std::move(known));
        unique.push_back(std::move(each));
    }
    styles = std::move(unique);
}

void RtfDefinitions::buildDefaults(const RtfLook& plain) {
    if (!keepsStyles_) {
        const Document nothing;
        RunProps run = runOf(defaultLook.value_or(plain), true);
        keepDifferent(run, *resolver_.run(nothing, emptyOf<ParagraphProps>(), emptyOf<RunProps>()));
        sheet_.defaultRun = share(std::move(run));
        sheet_.defaultParagraph = share(differenceOf(
            paragraphOf(defaultParagraph.value_or(RtfParagraph{}), true, {}), lookIn(nothing, std::nullopt)));
        for (Ref<Style>& each : sheet_.styles)
            if (each->kind == StyleKind::Paragraph && each->isDefault) {
                Style normal = *each;
                normal.paragraph = emptyOf<ParagraphProps>();
                normal.run = emptyOf<RunProps>();
                each = share(std::move(normal));
            }
    }
    Document defaults;
    StyleSheet sheet;
    sheet.defaultRun = sheet_.defaultRun;
    sheet.defaultParagraph = sheet_.defaultParagraph;
    defaults.styles = share(std::move(sheet));
    rootParagraph_ = lookIn(defaults, std::nullopt);
    rootRun_ = resolver_.run(defaults, emptyOf<ParagraphProps>(), emptyOf<RunProps>());
}

std::vector<std::size_t> RtfDefinitions::basesFirst() {
    std::map<std::pair<bool, int>, std::size_t> places;
    for (std::size_t i = 0; i < styles.size(); ++i)
        places.emplace(std::pair{styles[i].isCharacter, styles[i].number}, i);
    constexpr std::size_t New = 0, OnPath = mostStyles + 1;
    std::vector<std::size_t> lengths(styles.size(), New); // of the chain up to each
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < styles.size(); ++i) {
        std::vector<std::size_t> path;
        std::size_t length = 0;
        for (std::size_t at = i;;) {
            if (lengths[at] == OnPath) {
                styles[path.back()].basedOn.reset();
                break;
            }
            if (lengths[at] != New) {
                length = lengths[at];
                break;
            }
            lengths[at] = OnPath;
            path.push_back(at);
            const auto base = styles[at].basedOn
                                  ? places.find({styles[at].isCharacter, styles[at].basedOn.value_or(0)})
                                  : places.end();
            if (base == places.end())
                break;
            at = base->second;
        }
        for (; !path.empty(); path.pop_back()) {
            if (++length > mostStyles) {
                styles[path.back()].basedOn.reset();
                length = 1;
            }
            lengths[path.back()] = length;
            result.push_back(path.back());
        }
    }
    return result;
}

Style RtfDefinitions::styleFor(const RtfStyle& said) const {
    const StyleId& id = known_.at({said.isCharacter, said.number}).id;
    Style result = *sheet_.styles[places_.at(id)];
    result.id = id;
    result.kind = said.isCharacter ? StyleKind::Character : StyleKind::Paragraph;
    result.name = legalText(said.name.empty() ? toUtf16(id) : said.name);
    const auto idOf = [&](const std::optional<int>& number, bool isCharacter) -> std::optional<StyleId> {
        const auto found = number ? known_.find({isCharacter, *number}) : known_.end();
        return found == known_.end() ? std::nullopt : std::optional(found->second.id);
    };
    result.basedOn = idOf(said.basedOn, said.isCharacter);
    result.next = said.next == said.number ? std::nullopt : idOf(said.next, said.isCharacter);
    result.link = idOf(said.link, !said.isCharacter);
    result.hidden = said.isHidden;
    result.quickStyle = said.isQuick;
    result.priority = said.priority;
    return result;
}

void RtfDefinitions::put(Style style) {
    std::size_t names = style.name.size() * 2;
    for (const std::optional<StyleId>* const each : {&style.basedOn, &style.next, &style.link})
        names += *each ? (*each)->size() : 0;
    budget_.spend(names + 4 * style.id.size() + bytesOf(*style.paragraph) + bytesOf(*style.run));
    Ref<Style>& place = sheet_.styles[places_.at(style.id)];
    place = share(std::move(style));
}

void RtfDefinitions::buildCharacterStyle(const RtfStyle& said, std::map<int, RunProps>& done) {
    if (known_.at({true, said.number}).isKept)
        return;
    RunProps own = runOf(said.look, false);
    RunProps all;
    if (const auto base = said.basedOn ? done.find(*said.basedOn) : done.end(); base != done.end())
        all = base->second;
    keepDifferent(own, all);
    overlay(all, own);
    budget_.spend(bytesOf(all));
    done.emplace(said.number, std::move(all));
    Style style = styleFor(said);
    style.run = share(std::move(own));
    put(std::move(style));
}

void RtfDefinitions::buildParagraphStyle(const RtfStyle& said, std::map<int, RunProps>& done) {
    Known& known = known_.at({false, said.number});
    if (known.isKept) {
        ParagraphProps named;
        named.style = known.id;
        const auto around = share(std::move(named));
        known.look = lookIn(document_, known.id);
        budget_.spend(2 * bytesOf(*known.look.all) + 2 * bytesOf(*rootRun_));
        done.emplace(said.number, *resolver_.run(document_, around, emptyOf<RunProps>()));
        return;
    }
    const auto base = said.basedOn ? known_.find({false, *said.basedOn}) : known_.end();
    const bool hasBase = base != known_.end() && base->second.look.all;
    RunProps run = runOf(said.look, !areStylesInherited);
    RunProps allRun = hasBase ? done.at(base->first.second) : *rootRun_;
    keepDifferent(run, allRun);
    overlay(allRun, run);
    budget_.spend(bytesOf(allRun));
    done.emplace(said.number, std::move(allRun));

    const Look& below = hasBase ? base->second.look : rootParagraph_;
    ParagraphProps own = differenceOf(paragraphOf(said.paragraph, !areStylesInherited, {}), below);
    ParagraphProps withoutLevel = *below.withoutLevel;
    ParagraphProps all = own.numbering ? withoutLevel : *below.all;
    if (own.numbering)
        overlayLevel(all, *own.numbering, own.numberingLevel.value_or(0));
    overlay(all, own);
    overlay(withoutLevel, own);
    budget_.spend(bytesOf(all) + bytesOf(withoutLevel));
    known.look = {share(std::move(all)), share(std::move(withoutLevel))};

    Style style = styleFor(said);
    style.paragraph = share(std::move(own));
    style.run = share(std::move(run));
    put(std::move(style));
}

void RtfDefinitions::buildStyles() {
    // Those that are new keep the order of the file, though a base is made before what is based on it.
    for (const RtfStyle& each : styles) {
        Style place;
        place.id = known_.at({each.isCharacter, each.number}).id;
        place.custom = true;
        if (places_.try_emplace(place.id, sheet_.styles.size()).second)
            sheet_.styles.push_back(share(std::move(place)));
    }
    std::map<int, RunProps> characters, paragraphs; // effective, by number
    for (const std::size_t at : basesFirst())
        if (styles[at].isCharacter)
            buildCharacterStyle(styles[at], characters);
        else
            buildParagraphStyle(styles[at], paragraphs);
}

} // namespace de
