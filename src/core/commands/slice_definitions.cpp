#include "core/commands/slice_definitions.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string_view>

namespace de {

namespace {

// As the style resolver, which looks no further (SPEC 8.6).
constexpr std::size_t maxChain = 64;

// The name by which a style is the same in two documents.
std::u16string nameOf(const Style& style) {
    return style.name.empty() ? std::u16string(style.id.begin(), style.id.end()) : style.name;
}

std::string_view localName(std::string_view name) { return name.substr(name.find(':') + 1); }

// Whether an attribute names a person, such as w:author of a tracked change that we do not know.
bool namesPerson(std::string_view attribute) {
    constexpr std::array<std::string_view, 3> names{"author", "initials", "userId"};
    return std::ranges::find(names, localName(attribute)) != names.end();
}

// Whether some XML has text between its tags, or an attribute that names a person. XML that is more than
// tags, such as a comment, counts as text.
bool holdsTextOrPerson(std::string_view xml) {
    constexpr std::string_view spaces = " \t\r\n";
    char quote = 0;
    bool isInTag = false;
    std::string_view name; // of the attribute
    for (std::size_t i = 0; i < xml.size(); ++i) {
        const char c = xml[i];
        const bool isSpace = spaces.find(c) != std::string_view::npos;
        if (quote != 0) {
            quote = c == quote ? '\0' : quote;
        } else if (!isInTag) {
            if (c != '<' && !isSpace)
                return true;
            isInTag = c == '<';
            name = {};
            if (isInTag && i + 1 < xml.size() && (xml[i + 1] == '!' || xml[i + 1] == '?'))
                return true;
        } else if (c == '"' || c == '\'') {
            quote = c;
            name = {};
        } else if (c == '=') {
            if (namesPerson(name))
                return true;
        } else if (c == '>') {
            isInTag = false;
        } else if (!isSpace) { // a name goes on, or starts after a space
            const bool goesOn = !name.empty() && name.data() + name.size() == xml.data() + i;
            name = xml.substr(goesOn ? i - name.size() : i, goesOn ? name.size() + 1 : 1);
        }
    }
    return false;
}

bool mayNotCross(const OpaqueXml& element) {
    return !element.relationships.empty() || !element.plainText.empty() || holdsTextOrPerson(element.xml);
}

// Whether an unknown element or attribute of a list changes nothing about how it looks: IDs, and hints for
// Word's own dialogs and importers. Word writes them for nearly every list.
bool isInvisibleInList(std::string_view name) {
    constexpr std::array<std::string_view, 7> names{
        "nsid", "tmpl", "tplc", "durableId", "multiLevelType", "restartNumberingAfterBreak", "tentative"};
    return std::ranges::find(names, localName(name)) != names.end();
}

std::string_view elementName(std::string_view xml) {
    const std::size_t start = xml.find('<') + 1;
    return xml.substr(start, xml.find_first_of(" \t\r\n/>", start) - start);
}

} // namespace

SliceDefinitions::SliceDefinitions(const Document& source, const Document& target, IdSource& ids,
                                   DropReport& dropped)
    : source_(source), target_(target), ids_(ids), dropped_(dropped), isSame_(source.id == target.id),
      sourceStyles_(*source.styles), targetStyles_(*target.styles) {
    for (const Ref<Style>& style : target.styles->styles) {
        targetNames_.try_emplace({style->kind, nameOf(*style)}, style.get());
        takenIds_.insert(style->id);
    }
}

bool SliceDefinitions::clean(UnknownProps& unknown) {
    if (isSame_)
        return false;
    const std::size_t count = std::erase_if(unknown.elements, mayNotCross) +
                              std::erase_if(unknown.attributes, [](const UnknownAttribute& each) {
                                  return namesPerson(each.name);
                              });
    if (count > 0)
        dropped_[Dropped::UnknownFormatting] += count;
    return count > 0;
}

// What a list has beyond our fields ties it to its document: pictures for bullets, and an identity by which
// Word would take two lists for one. So another document gets none of it.
void SliceDefinitions::clear(UnknownProps& unknown) {
    if (isSame_)
        return;
    const auto count = std::ranges::count_if(
                           unknown.elements,
                           [](const OpaqueXml& each) { return !isInvisibleInList(elementName(each.xml)); }) +
                       std::ranges::count_if(unknown.attributes, [](const UnknownAttribute& each) {
                           return !isInvisibleInList(each.name);
                       });
    if (count > 0)
        dropped_[Dropped::UnknownFormatting] += static_cast<std::size_t>(count);
    unknown = {};
}

// --- Properties

Ref<RunProps> SliceDefinitions::renewed(const Ref<RunProps>& props) {
    if (!props)
        return props;
    const auto known = runs_.find(props);
    if (known != runs_.end())
        return known->second;
    Ref<RunProps> result = changed(props, [this](RunProps& copy) {
        const bool isRenewed = renew(copy.style, StyleKind::Character);
        return clean(copy.unknown) || isRenewed;
    });
    return runs_.emplace(props, std::move(result)).first->second;
}

Ref<ParagraphProps> SliceDefinitions::renewed(const Ref<ParagraphProps>& props) {
    if (!props)
        return props;
    const auto known = paragraphs_.find(props);
    if (known != paragraphs_.end())
        return known->second;
    Ref<ParagraphProps> result = changed(props, [this](ParagraphProps& copy) {
        const bool isRenewed = renew(copy.style, StyleKind::Paragraph);
        const bool isListed = renewList(copy);
        return clean(copy.unknown) || isRenewed || isListed;
    });
    return paragraphs_.emplace(props, std::move(result)).first->second;
}

Ref<TableProps> SliceDefinitions::renewed(const Ref<TableProps>& props) {
    if (!props)
        return props;
    return changed(props, [this](TableProps& copy) {
        const bool isRenewed = renew(copy.style, StyleKind::Table);
        return clean(copy.unknown) || isRenewed;
    });
}

bool SliceDefinitions::renew(std::optional<StyleId>& style, StyleKind kind) {
    if (!style)
        return false;
    std::optional<StyleId> now = styleFor(*style, kind);
    const bool isChanged = now != style;
    style = std::move(now);
    return isChanged;
}

bool SliceDefinitions::renewList(ParagraphProps& props) {
    if (!props.numbering || *props.numbering == NumId{})
        return false;
    const std::optional<NumId> now = listFor(*props.numbering);
    const bool isChanged = now != props.numbering;
    props.numbering = now;
    return isChanged;
}

// --- Styles

std::optional<StyleId> SliceDefinitions::styleFor(const StyleId& id, StyleKind kind) {
    if (isSame_ && targetStyles_.find(id, kind))
        return id;
    const auto known = styles_.find({kind, id});
    if (known != styles_.end())
        return known->second;
    const Style* style = sourceStyles_.find(id, kind);
    std::optional<StyleId> result;
    if (!style) {
        if (isSame_)
            result = id;
        else
            ++dropped_[Dropped::UnknownFormatting];
    } else if (const auto twin = targetNames_.find({kind, nameOf(*style)}); twin != targetNames_.end()) {
        result = twin->second->id;
    } else {
        result = freeId(id);
        Style& added = addedStyles_.emplace_back(*style);
        added.id = *result;
        added.isDefault = false; // the target has its own
    }
    styles_.emplace(std::pair(kind, id), result);
    return result;
}

StyleId SliceDefinitions::freeId(const StyleId& wanted) {
    StyleId result = wanted;
    for (std::size_t number = 2; result.empty() || !takenIds_.insert(result).second; ++number)
        result = wanted + std::to_string(number);
    return result;
}

void SliceDefinitions::finish(Style& style) {
    renew(style.basedOn, style.kind);
    renew(style.next, StyleKind::Paragraph);
    renew(style.link, style.kind == StyleKind::Character ? StyleKind::Paragraph : StyleKind::Character);
    const auto renewAll = [this](auto& owner) { // the style or a part of it
        owner.paragraph = renewed(owner.paragraph);
        owner.run = renewed(owner.run);
        owner.table = renewed(owner.table);
        owner.row = renewed(owner.row);
        owner.cell = renewed(owner.cell);
        clean(owner.unknown);
    };
    renewAll(style);
    std::ranges::for_each(style.parts, renewAll);
}

// A style whose chain comes back to it, or is longer than any reader follows, is based on nothing.
void SliceDefinitions::cutChains(std::vector<Style>& added) {
    std::unordered_map<std::string_view, Style*> byId;
    for (Style& style : added)
        byId.emplace(style.id, &style);
    for (Style& style : added) {
        std::size_t length = 0;
        for (std::optional<StyleId> next = style.basedOn; next;) {
            if (++length > maxChain) { // a cycle has no end
                style.basedOn.reset();
                ++dropped_[Dropped::UnknownFormatting];
                break;
            }
            const auto own = byId.find(*next);
            const Style* parent = own != byId.end() ? own->second : targetStyles_.find(*next, style.kind);
            next = parent ? parent->basedOn : std::nullopt;
        }
    }
}

// --- Lists

std::optional<NumId> SliceDefinitions::listFor(NumId id) {
    if (isSame_ && target_.numbering->findInstance(id))
        return id;
    const auto known = lists_.find(id);
    if (known != lists_.end())
        return known->second;
    const NumberingInstance* list = source_.numbering->findInstance(id);
    std::optional<NumId> result;
    if (list && source_.numbering->findAbstract(list->abstractId)) {
        // Within one document an ID is never used for something else, so a list that was undone returns.
        result = isSame_ ? id : ids_.next<NumId>();
        addedLists_.push_back(*list);
        addedLists_.back().id = *result;
    } else {
        ++dropped_[Dropped::UnknownFormatting];
    }
    lists_.emplace(id, result);
    return result;
}

AbstractNumId SliceDefinitions::definitionFor(AbstractNumId id) {
    if (isSame_ && target_.numbering->findAbstract(id))
        return id;
    const auto [known, isNew] = definitions_.try_emplace(id, id);
    if (isNew) {
        known->second = isSame_ ? id : ids_.next<AbstractNumId>();
        addedDefinitions_.push_back(*source_.numbering->findAbstract(id));
        addedDefinitions_.back().id = known->second;
    }
    return known->second;
}

void SliceDefinitions::finish(NumberingLevel& level) {
    renew(level.paragraphStyle, StyleKind::Paragraph);
    level.paragraph = renewed(level.paragraph);
    level.run = renewed(level.run);
    clear(level.unknown);
}

void SliceDefinitions::finish(AbstractNumbering& definition) {
    renew(definition.styleLink, StyleKind::Numbering);
    renew(definition.numStyleLink, StyleKind::Numbering);
    if (!isSame_ && definition.styleLink && targetStyles_.find(*definition.styleLink, StyleKind::Numbering))
        definition.styleLink.reset(); // the target's style has a definition
    for (NumberingLevel& level : definition.levels)
        finish(level);
    clear(definition.unknown);
}

void SliceDefinitions::finish(NumberingInstance& list) {
    list.abstractId = definitionFor(list.abstractId);
    for (LevelOverride& each : list.overrides) {
        if (each.definition)
            finish(*each.definition);
        clear(each.unknown);
    }
    clear(list.unknown);
}

std::vector<Step> SliceDefinitions::steps() {
    // By value: finishing one may add others, which moves the vectors.
    const auto finishFrom = [this](std::size_t& done, auto& added) {
        for (; done < added.size(); ++done) {
            auto each = added[done];
            finish(each);
            added[done] = std::move(each);
        }
    };
    std::size_t styles = 0;
    std::size_t definitions = 0;
    std::size_t lists = 0;
    while (styles < addedStyles_.size() || definitions < addedDefinitions_.size() ||
           lists < addedLists_.size()) {
        finishFrom(styles, addedStyles_);
        finishFrom(lists, addedLists_);
        finishFrom(definitions, addedDefinitions_);
    }

    std::vector<Step> result;
    if (!addedLists_.empty()) {
        Numbering numbering = *target_.numbering;
        numbering.abstracts.insert(numbering.abstracts.end(), addedDefinitions_.begin(),
                                   addedDefinitions_.end());
        numbering.instances.insert(numbering.instances.end(), addedLists_.begin(), addedLists_.end());
        result.emplace_back(SetPart{std::make_shared<const Numbering>(std::move(numbering))});
    }
    if (!addedStyles_.empty()) {
        cutChains(addedStyles_);
        StyleSheet sheet = *target_.styles;
        for (Style& style : addedStyles_)
            sheet.styles.push_back(std::make_shared<const Style>(std::move(style)));
        result.emplace_back(SetPart{std::make_shared<const StyleSheet>(std::move(sheet))});
    }
    return result;
}

} // namespace de
