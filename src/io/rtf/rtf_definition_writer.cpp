#include "io/rtf/rtf_definition_writer.h"

#include "core/style/overlay.h"
#include "io/rtf/rtf_names.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>

namespace de {

namespace {

constexpr std::uint32_t levelCount = maxListLevel + 1;

std::string byte(std::size_t number) {
    constexpr std::string_view digits = "0123456789abcdef";
    return {'\\', '\'', digits[number / 16 % 16], digits[number % 16]};
}

// `text` as RTF has it: with its length in front, and the numbers of levels as bytes.
std::string levelText(std::u16string_view text) {
    constexpr std::size_t mostLength = 255;
    std::string content, places;
    std::size_t length = 0;
    for (std::size_t i = 0; i < text.size() && length < mostLength; ++i) {
        if (length + 1 == mostLength && (text[i] & 0xFC00U) == 0xD800U)
            break; // not half of a character
        ++length;
        const bool isNumber =
            text[i] == u'%' && i + 1 < text.size() && text[i + 1] >= u'1' && text[i + 1] <= u'9';
        if (isNumber) {
            content += byte(static_cast<std::size_t>(text[++i] - u'1'));
            places += byte(length);
        } else {
            content += rtfText(text.substr(i, 1), true);
        }
    }
    return "{\\leveltext" + byte(length) + content + ";}{\\levelnumbers" + places + ";}";
}

} // namespace

RtfDefinitionWriter::RtfDefinitionWriter(const Document& document, StyleResolver& resolver,
                                         RtfLookWriter& looks)
    : document_(document), resolver_(resolver), looks_(looks), styles_(*document.styles),
      levels_(*document.numbering, styles_) {
    const Style* const standard = styles_.fallback(StyleKind::Paragraph);
    met_.push_back(standard);
    if (standard != nullptr)
        numbers_.emplace(Key{StyleKind::Paragraph, standard->id}, 0);
}

// ---- Styles ----------------------------------------------------------------------------------------------

int RtfDefinitionWriter::numberOf(StyleKind kind, std::string_view id) {
    const Style* const found = styles_.find(id, kind);
    if (found == nullptr || (kind == StyleKind::Character && found->isDefault))
        return 0;
    const auto [known, isNew] = numbers_.try_emplace(Key{kind, found->id}, static_cast<int>(met_.size()));
    if (isNew)
        met_.push_back(found);
    return known->second;
}

void RtfDefinitionWriter::addAllStyles() {
    for (const Ref<Style>& each : document_.styles->styles)
        if (each->kind == StyleKind::Paragraph || each->kind == StyleKind::Character)
            static_cast<void>(numberOf(each->kind, each->id));
}

std::string RtfDefinitionWriter::paragraphStyle(std::string_view id) {
    const int number = numberOf(StyleKind::Paragraph, id);
    return number == 0 ? std::string() : rtfWord("s", number);
}

std::string RtfDefinitionWriter::characterStyle(std::string_view id) {
    const int number = numberOf(StyleKind::Character, id);
    return number == 0 ? std::string() : rtfWord("cs", number);
}

std::string RtfDefinitionWriter::relation(std::string_view word, StyleKind kind,
                                          const std::optional<StyleId>& id) const {
    const auto found = id ? numbers_.find(Key{kind, *id}) : numbers_.end();
    return found == numbers_.end() ? std::string() : rtfWord(word, found->second);
}

std::string RtfDefinitionWriter::style(const Style& style, int number) {
    const bool isCharacter = style.kind == StyleKind::Character;
    std::string result;
    RunProps look;
    if (isCharacter) {
        std::vector<const Style*> chain; // a circle ends somewhere too
        for (const Style* at = &style; at != nullptr && chain.size() < 64;
             at = at->basedOn ? styles_.find(*at->basedOn, StyleKind::Character) : nullptr)
            chain.push_back(at);
        for (; !chain.empty(); chain.pop_back())
            overlay(look, *chain.back()->run);
        result = "{\\*" + rtfWord("cs", number) + "\\additive";
    } else {
        ParagraphProps named;
        named.style = style.id;
        const auto direct = std::make_shared<const ParagraphProps>(std::move(named));
        const Ref<ParagraphProps> props = resolver_.paragraph(document_, direct);
        look = withoutUsual(*resolver_.run(document_, direct, emptyOf<RunProps>()));
        result = "{" + rtfWord("s", number) + looks_.paragraph(withoutUsual(*props)) +
                 list(props->numbering.value_or(NumId{}), props->numberingLevel.value_or(0));
    }
    result += looks_.characters(look) + relation("sbasedon", style.kind, style.basedOn) +
              relation("snext", style.kind, style.next) +
              relation("slink", isCharacter ? StyleKind::Paragraph : StyleKind::Character, style.link);
    if (style.hidden)
        result += "\\shidden";
    if (style.quickStyle)
        result += "\\sqformat";
    if (style.priority)
        result += rtfWord("spriority", std::clamp(*style.priority, 0, 99));
    std::u16string name = style.name;
    std::ranges::replace(name, u';', u',');
    return result + " " + rtfText(name) + ";}\n";
}

std::string RtfDefinitionWriter::styleSheet() {
    std::string result = "{\\stylesheet\n";
    if (met_.front() == nullptr)
        result += "{\\s0 Normal;}\n";
    for (std::size_t i = 0; i < met_.size(); ++i)
        if (met_[i] != nullptr)
            result += style(*met_[i], static_cast<int>(i));
    return result + "}\n";
}

std::string RtfDefinitionWriter::defaults() {
    Document only;
    StyleSheet sheet;
    sheet.defaultParagraph = document_.styles->defaultParagraph;
    sheet.defaultRun = document_.styles->defaultRun;
    only.styles = std::make_shared<const StyleSheet>(std::move(sheet));
    StyleResolver resolver;
    const Ref<RunProps> run = resolver.run(only, emptyOf<ParagraphProps>(), emptyOf<RunProps>());
    static_cast<void>(looks_.fontNumber(run->fontAscii.value_or(u""))); // the first one, which is \deff0
    return "{\\*\\defchp" + looks_.characters(withoutUsual(*run)) + "}\n{\\*\\defpap" +
           looks_.paragraph(withoutUsual(*resolver.paragraph(only, emptyOf<ParagraphProps>()))) + "}\n";
}

// ---- Lists -----------------------------------------------------------------------------------------------

std::string RtfDefinitionWriter::list(NumId list, std::uint32_t level) {
    const ListLevel* const found = levels_.find(list, level);
    // A level that the list does not define shows no number and counts for none. In the file it would be one.
    if (found == nullptr || found->level == nullptr)
        return {};
    const auto [known, isNew] = listNumbers_.try_emplace(list, static_cast<int>(lists_.size()) + 1);
    if (isNew)
        lists_.push_back(list);
    return rtfWord("ls", known->second) + rtfWord("ilvl", std::min(level, maxListLevel));
}

std::string RtfDefinitionWriter::level(const NumberingLevel& level) {
    const auto format = std::ranges::find(numberFormats, level.format, &RtfNumberFormat::format);
    const int number = format == numberFormats.end() ? 0 : format->number;
    const int side = level.alignment == Alignment::Center ? 1 : level.alignment == Alignment::End ? 2 : 0;
    const int suffix = level.suffix == LabelSuffix::Space ? 1 : level.suffix == LabelSuffix::Nothing ? 2 : 0;
    std::string result = "{\\listlevel" + rtfWord("levelnfc", number) + rtfWord("levelnfcn", number) +
                         rtfWord("leveljc", side) + rtfWord("leveljcn", side) +
                         rtfWord("levelfollow", suffix) +
                         rtfWord("levelstartat", std::min(level.start, 0x7FFFFFFFU));
    if (level.legal)
        result += "\\levellegal1";
    if (level.restartAfter == 0U)
        result += "\\levelnorestart1";
    result += levelText(level.text);
    // Not \s0: in a level that says nothing, also for the reader.
    if (const std::string style = relation("s", StyleKind::Paragraph, level.paragraphStyle); style != "\\s0")
        result += style;
    return result + looks_.characters(*level.run) + looks_.paragraph(*level.paragraph) + "}\n";
}

std::string RtfDefinitionWriter::listTables() {
    if (lists_.empty())
        return {};
    NumberingLevel nothing; // in the place of an undefined level, whose number others may show
    nothing.suffix = LabelSuffix::Nothing;
    std::map<const AbstractNumbering*, std::size_t> definitions; // with their IDs
    std::string tables = "{\\*\\listtable\n", overrides = "{\\*\\listoverridetable\n";
    for (std::size_t i = 0; i < lists_.size(); ++i) {
        std::array<ListLevel, levelCount> levels;
        for (std::uint32_t each = 0; each < levelCount; ++each)
            levels[each] = *levels_.find(lists_[i], each);
        const AbstractNumbering& definition = *levels.front().definition;
        const auto own = [&](std::uint32_t each) -> const NumberingLevel* {
            const auto found = std::ranges::find(definition.levels, each, &NumberingLevel::level);
            return found == definition.levels.end() ? nullptr : &*found;
        };
        const auto [known, isNew] = definitions.try_emplace(&definition, definitions.size() + 1);
        const std::string id = rtfWord("listid", static_cast<std::int64_t>(known->second));
        if (isNew) {
            tables += "{\\list" + rtfWord("listtemplateid", static_cast<std::int64_t>(known->second)) + "\n";
            for (std::uint32_t each = 0; each < levelCount; ++each)
                tables += level(own(each) == nullptr ? nothing : *own(each));
            tables += "{\\listname ;}" + id + "}\n";
        }
        std::uint32_t count = 0; // of levels up to the last that is another one
        std::array<std::string, levelCount> changes;
        for (std::uint32_t each = 0; each < levelCount; ++each) {
            const NumberingLevel* const shown = levels[each].level;
            const bool isOther = shown != nullptr && shown != own(each);
            if (isOther || levels[each].startOverride)
                count = each + 1;
            NumberingLevel start = shown == nullptr ? nothing : *shown;
            start.start = levels[each].startOverride.value_or(start.start);
            changes[each] = "{\\lfolevel";
            if (levels[each].startOverride)
                changes[each] += "\\listoverridestartat";
            if (isOther)
                changes[each] += "\\listoverrideformat" + level(start);
            else if (levels[each].startOverride)
                changes[each] += rtfWord("levelstartat", start.start);
            changes[each] += '}';
        }
        overrides += "{\\listoverride" + id + rtfWord("listoverridecount", count);
        for (std::uint32_t each = 0; each < count; ++each)
            overrides += changes[each];
        overrides += rtfWord("ls", static_cast<std::int64_t>(i) + 1) + "}\n";
    }
    return tables + "}\n" + overrides + "}\n";
}

} // namespace de
