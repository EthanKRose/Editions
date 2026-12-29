// The part of RtfReading that takes what a group had, at its end.
#include "core/derived/field_instruction.h"
#include "core/text/legal_text.h"
#include "io/base/unicode.h"
#include "io/rtf/rtf_reading.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace de {

namespace {

constexpr std::u16string_view plainFields = u"fields, which stay as text";

// The link that the code of a field is, or nothing for other fields.
std::optional<Link> linkOf(const std::u16string& code) {
    const FieldInstruction read = parseInstruction(legalText(code), u"lot");
    if (read.words.empty() || !equalIgnoringCase(read.words[0], u"HYPERLINK"))
        return {};
    Link link;
    if (read.words.size() > 1)
        link.url = read.words[1];
    const auto valueOf = [&](char16_t letter) {
        const FieldSwitch* const found = read.find(letter);
        return found == nullptr ? std::u16string() : found->value.value_or(std::u16string());
    };
    link.anchor = valueOf(u'l');
    link.tooltip = valueOf(u'o');
    if (link.url.starts_with(u'#') && link.anchor.empty()) {
        link.anchor = link.url.substr(1);
        link.url.clear();
    }
    return link.url.empty() && link.anchor.empty() ? std::nullopt : std::optional(std::move(link));
}

// A font, style or list can be named by any number of texts, so nothing here is endless. Word takes 253.
constexpr std::size_t longestName = 255;
constexpr std::size_t longestLabel = 100; // on each side of the number: a list has room for 255 in all

std::u16string trimmed(std::u16string_view text) {
    const std::size_t start = text.find_first_not_of(u' ');
    if (start == std::u16string_view::npos)
        return {};
    return std::u16string(text.substr(start, text.find_last_not_of(u' ') - start + 1));
}

// Up to the `;`.
std::u16string nameIn(std::u16string_view text) {
    return trimmed(trimmed(text.substr(0, text.find(u';'))).substr(0, longestName));
}

// macOS names the fonts of a family one by one, such as "Helvetica-Bold", and says \b too.
std::u16string familyOf(std::u16string name) {
    for (const std::u16string_view end :
         {u"-Roman", u"-Regular", u"-Bold", u"-Italic", u"-Oblique", u"-BoldItalic", u"-BoldOblique"})
        if (name.size() > end.size() && name.ends_with(end))
            return name.substr(0, name.size() - end.size());
    return name;
}

} // namespace

void RtfReading::finishFont() {
    RtfFont& font = definitions.fonts[fontNow];
    std::u16string name = legalText(nameIn(collected));
    collected.clear();
    if (name.empty())
        return;
    font.name = isFromMac ? familyOf(std::move(name)) : std::move(name);
}

void RtfReading::finishStyle(State& closed) {
    if (!isStyleWanted || isBuilt_)
        return;
    budget.spend(sizeof(RtfStyle) + collected.size() * 2);
    style.name = nameIn(collected);
    style.look = closed.look;
    style.look.style = 0;
    style.paragraph = closed.paragraph;
    style.paragraph.style = 0;
    definitions.styles.push_back(std::move(style));
}

void RtfReading::finishField(const State& closed) {
    if (closed.field == 0)
        return;
    FieldDraft& field = fields[closed.field - 1];
    if (std::optional<Link> link = linkOf(field.code))
        field.link = blocks.addLink(std::move(*link));
    else
        tell(LossSeverity::Approximated, LossCode::NotInFormat, plainFields);
}

RtfLevel* RtfReading::levelNow() {
    if (isInOverrides) {
        auto& all = definitions.overrides;
        return all.empty() || all.back().levels.empty() ? nullptr : &all.back().levels.back().level;
    }
    auto& all = definitions.lists;
    return all.empty() || all.back().levels.empty() ? nullptr : &all.back().levels.back();
}

void RtfReading::finish(State& closed) {
    switch (closed.place) {
    case Place::Fonts:
        finishFont();
        break;
    case Place::Style:
        finishStyle(closed);
        break;
    case Place::Defaults:
        definitions.defaultLook = closed.look;
        break;
    case Place::ParagraphDefaults:
        definitions.defaultParagraph = closed.paragraph;
        break;
    case Place::Level:
        if (RtfLevel* const level = levelNow()) { // none if a list began in it
            level->look = closed.look;
            level->paragraph = closed.paragraph;
        }
        break;
    case Place::LevelText:
        if (RtfLevel* const level = levelNow())
            level->text = collected;
        break;
    case Place::OldList:
        if (!hasOldList || states.empty())
            break;
        if (oldLists_.empty() || oldLists_.back() != oldList) {
            budget.spend(sizeof(RtfOldList) + (oldList.before.size() + oldList.after.size()) * 4);
            oldLists_.push_back(oldList);
        }
        paragraph().oldList = oldLists_.size();
        break;
    case Place::OldListBefore:
        oldList.before = collected.substr(0, longestLabel);
        break;
    case Place::OldListAfter:
        oldList.after = collected.substr(0, longestLabel);
        break;
    case Place::Label:
        blocks.setLabel(collected, closed.look);
        break;
    case Place::FieldCode:
        finishField(closed);
        break;
    case Place::Picture:
        if (std::optional<Image> image = imageOf(std::exchange(picture, {})); image && !states.empty()) {
            budget.spend(sizeof(Image));
            addObject(std::make_shared<const Image>(std::move(*image)));
        } else {
            tell(LossSeverity::Lost, LossCode::UnreadablePicture, u"");
        }
        break;
    case Place::PropertyName:
        collectedName = toUtf8(collected);
        break;
    case Place::PropertyValue:
        if (collectedName == "wzDescription")
            picture.altText = collected;
        break;
    case Place::Bookmark:
        if (!collected.starts_with(u'_')) // hidden
            lose(u"bookmarks");
        break;
    case Place::Generator:
        definitions.areStylesInherited = collected.starts_with(u"LibreOffice");
        break;
    case Place::Body:
    case Place::Nowhere:
    case Place::Colors:
    case Place::Styles:
        break;
    }
}

} // namespace de
