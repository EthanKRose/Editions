#include "io/rtf/rtf_reading.h"

#include "core/derived/field_instruction.h"
#include "core/text/legal_text.h"
#include "io/base/unicode.h"
#include "io/rtf/rtf_code_pages.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace de {

namespace {

constexpr std::u16string_view acceptedChanges = u"tracked changes, which are accepted";
} // namespace

RtfReading::RtfReading(std::string_view file, const Document& blank, bool keepsStyles, const Limits& limits,
                       const CancelToken& cancel, ImportResult& result)
    : lexer(file), budget{limits.keptBytes}, definitions(blank, keepsStyles, budget),
      blocks(definitions, limits, budget), limits_(limits), cancel_(cancel), result_(result) {}

void RtfReading::tell(LossSeverity severity, LossCode code, std::u16string_view what) {
    result_.report.add(severity, code, what);
}

int RtfReading::inRange(int value, int least, int most) {
    const int result = std::clamp(value, least, most);
    if (result != value)
        tell(LossSeverity::Approximated, LossCode::OutOfRange, toUtf16(word));
    return result;
}

// ---- The file --------------------------------------------------------------------------------------------

void RtfReading::read() {
    states.reserve(limits_.rtfDepth);
    do {
        constexpr std::size_t oftenEnough = 4096;
        if (++tokens_ % oftenEnough == 0 && cancel_.stop_requested())
            throw RtfStopped{cancelledError()};
        run(lexer.next());
    } while (!states.empty());
    buildOnce();
    states.push_back(std::move(last_));
    endsOpen_ = blocks.hasContent() && !paragraph().isInTable;
    if (endsOpen_)
        endParagraph();
    else if (blocks.hasContent())
        endCell();
    blocks.endTable(row);
}

void RtfReading::run(const RtfToken& token) {
    using Kind = RtfToken::Kind;
    if (token.kind != Kind::Text && token.kind != Kind::Hex && token.kind != Kind::Symbol) {
        toSkip_ = 0;
        endBytes();
    }
    const bool isStarred = std::exchange(isStarred_, false);
    switch (token.kind) {
    case Kind::Open:
        open();
        break;
    case Kind::Close:
        close();
        break;
    case Kind::Word: {
        word = token.text;
        const auto found = rtfWords().find(word);
        if (found != rtfWords().end()) {
            found->second(*this, token.number);
        } else if (isStarred) {
            tell(LossSeverity::Lost, LossCode::UnknownElement, toUtf16(word));
            skipGroup();
        }
        break;
    }
    case Kind::Symbol:
        if (toSkip_ > 0)
            --toSkip_;
        else
            runSymbol(token.byte);
        break;
    case Kind::Hex:
        if (toSkip_ > 0) {
            --toSkip_;
            break;
        }
        addBytes(std::string_view(reinterpret_cast<const char*>(&token.byte), 1));
        break;
    case Kind::Text: {
        const std::size_t skipped = std::min(toSkip_, token.text.size());
        toSkip_ -= skipped;
        addBytes(token.text.substr(skipped));
        break;
    }
    case Kind::End: // too early
        result_.isPartial = true;
        tell(LossSeverity::Lost, LossCode::DamagedPart, u"the end of the file");
        while (!states.empty())
            close();
    }
}

void RtfReading::runSymbol(unsigned char symbol) {
    switch (symbol) {
    case '*':
        isStarred_ = true;
        break;
    case '\\':
    case '{':
    case '}':
        addText(std::u16string(1, char16_t{symbol}));
        break;
    case '~':
        addText(u"\u00A0");
        break;
    case '_':
        addText(u"\u2011");
        break;
    case '-':
        addText(u"\u00AD");
        break;
    case '\t':
        addText(u"\t");
        break;
    case '\r':
    case '\n':
        endParagraph();
        break;
    default:
        break;
    }
}

void RtfReading::open() {
    if (states.size() == limits_.rtfDepth)
        throw RtfStopped{tooMany("groups inside one another", limits_.rtfDepth)};
    if (states.empty()) {
        states.emplace_back();
        return;
    }
    State next = states.back();
    next.isFirst = next.opensField = false;
    if (next.place == Place::Styles) {
        next.place = Place::Style;
        next.isFirst = true;
        next.look = plain;
        next.look.said = {};
        next.paragraph = {};
        style = {};
        isStyleWanted = true;
        collected.clear();
    }
    states.push_back(std::move(next));
}

void RtfReading::close() {
    State closed = std::move(states.back());
    states.pop_back();
    if (closed.isFirst)
        finish(closed);
    if (closed.opensField)
        fields.pop_back();
    if (states.empty()) {
        last_ = std::move(closed);
        last_.place = Place::Body;
    }
}

void RtfReading::enter(Place place) {
    now().place = place;
    now().isFirst = true;
    if (place != Place::FieldCode)
        collected.clear();
}

void RtfReading::skipGroup() {
    for (std::size_t depth = 1; depth > 0;) {
        constexpr std::size_t oftenEnough = 4096;
        if (++tokens_ % oftenEnough == 0 && cancel_.stop_requested())
            throw RtfStopped{cancelledError()};
        const RtfToken token = lexer.next();
        if (token.kind == RtfToken::Kind::Open) {
            if (states.size() + depth++ == limits_.rtfDepth)
                throw RtfStopped{tooMany("groups inside one another", limits_.rtfDepth)};
        } else if (token.kind == RtfToken::Kind::Close) {
            --depth;
        } else if (token.kind == RtfToken::Kind::Word && token.text == "bin") {
            static_cast<void>(lexer.take(static_cast<std::size_t>(std::max(token.number.value_or(0), 0))));
        } else if (token.kind == RtfToken::Kind::End) {
            run(token);
            return;
        }
    }
    close();
}

// ---- Text ------------------------------------------------------------------------------------------------

// The one for characters of the script that \loch, \hich or \dbch has said.
int RtfReading::textFont() const {
    const RtfLook& now = states.back().look;
    if (states.back().script == Script::East && now.said.has(RtfLook::Field::EastFont))
        return now.eastFont;
    if (states.back().script == Script::High && now.said.has(RtfLook::Field::HighFont))
        return now.highFont;
    return now.font;
}

int RtfReading::codePageNow() const {
    const auto font = definitions.fonts.find(isIn(Place::Fonts) ? fontNow : textFont());
    if (font == definitions.fonts.end())
        return codePage;
    const int ofCharset = codePageOfCharset(font->second.charset.value_or(1));
    const int result = font->second.codePage.value_or(ofCharset == 0 ? codePage : ofCharset);
    // Names and addresses are no signs, whatever the font around them.
    const bool showsSigns = isIn(Place::Body) || isIn(Place::Label) || isIn(Place::LevelText) ||
                            isIn(Place::OldListBefore) || isIn(Place::OldListAfter);
    return result == symbolCodePage && !showsSigns ? codePage : result;
}

void RtfReading::addByte(unsigned char byte, std::u16string& into) {
    if (firstByte_) {
        endBytes();
        return;
    }
    // Characters of ASCII are the same in all code pages but that of signs.
    if (byte < 0x80 && states.back().script != Script::East && codePageNow() != symbolCodePage) {
        into += char16_t{byte};
        return;
    }
    const int page = codePageNow();
    const CodePageKind kind = kindOf(page);
    if (kind == CodePageKind::TwoBytes && isFirstOfTwo(page, byte)) {
        addText(into);
        into.clear();
        firstByte_ = page;
        return;
    }
    if (kind == CodePageKind::Unknown)
        tell(LossSeverity::Lost, LossCode::Encoding, u"code page " + toUtf16(std::to_string(page)));
    const char16_t character = characterOf(kind == CodePageKind::Unknown ? 1252 : page, byte);
    if (kind == CodePageKind::TwoBytes && character == u'\uFFFD')
        tell(LossSeverity::Lost, LossCode::Encoding, u"code page " + toUtf16(std::to_string(page)));
    into += character;
}

void RtfReading::endBytes() {
    if (!firstByte_)
        return;
    // shortcut: the tables of East Asia are large, and programs since 1997 write \u; add them if files need
    // it
    tell(LossSeverity::Lost, LossCode::Encoding, u"code page " + toUtf16(std::to_string(*firstByte_)));
    firstByte_.reset();
    addText(u"\uFFFD");
}

void RtfReading::addBytes(std::string_view bytes) {
    if (states.empty() || isIn(Place::Nowhere))
        return;
    if (isIn(Place::Picture)) {
        picture.addDigits(bytes);
        return;
    }
    if (isIn(Place::LevelText)) { // where bytes are numbers too
        const int page = kindOf(codePageNow()) == CodePageKind::Known ? codePageNow() : 1252;
        for (const char each : bytes) {
            const auto byte = static_cast<unsigned char>(each);
            const bool isLength = collected.empty();
            collected += isLength || byte < 0x20 ? char16_t{byte} : characterOf(page, byte);
        }
        return;
    }
    std::u16string text;
    text.reserve(bytes.size());
    for (const char each : bytes) {
        const auto byte = static_cast<unsigned char>(each);
        if (byte >= 0x20 || byte == '\t' || firstByte_)
            addByte(byte, text);
    }
    addText(text);
}

void RtfReading::addText(std::u16string_view text) {
    if (text.empty())
        return;
    switch (now().place) {
    case Place::Body:
        if (now().isDeleted) {
            lose(acceptedChanges);
            return;
        }
        startSection();
        blocks.add(text, look(), now().link);
        break;
    case Place::FieldCode:
        if (now().field > 0)
            fields[now().field - 1].code += text;
        break;
    case Place::Colors:
        for (const char16_t each : text)
            if (each == u';') {
                budget.spend(sizeof(std::uint32_t) * 2);
                definitions.colors.push_back(std::exchange(colorNow, std::nullopt));
            }
        break;
    case Place::Fonts:
        for (const char16_t each : text)
            if (each == u';')
                finishFont();
            else
                collected += each;
        break;
    case Place::Style:
    case Place::LevelText:
    case Place::OldListBefore:
    case Place::OldListAfter:
    case Place::Label:
    case Place::PropertyName:
    case Place::PropertyValue:
    case Place::Bookmark:
    case Place::Generator:
        collected += text;
        break;
    case Place::Nowhere:
    case Place::Styles:
    case Place::Defaults:
    case Place::ParagraphDefaults:
    case Place::Level:
    case Place::OldList:
    case Place::Picture:
        break;
    }
}

void RtfReading::addUnit(char16_t unit) {
    addText(std::u16string_view(&unit, 1));
    toSkip_ = now().replaced;
}

void RtfReading::addObject(InlineObject object) {
    if (!isIn(Place::Body) || now().isDeleted)
        return;
    startSection();
    blocks.add(std::move(object), look(), now().link);
}

// Programs that know no sections see a new page, as here.
void RtfReading::startSection() {
    if (!std::exchange(isNewSection, false))
        return;
    tell(LossSeverity::Approximated, LossCode::NotInFormat, u"page setup of sections");
    if (isNewPage)
        blocks.add(std::make_shared<const Break>(), look(), 0);
}

// ---- Paragraphs and tables -------------------------------------------------------------------------------

void RtfReading::buildOnce() {
    if (!std::exchange(isBuilt_, true))
        definitions.build(plain);
}

NumId RtfReading::oldListNow() {
    const std::size_t number = paragraph().oldList;
    if (number == 0 || definitions.hasList(paragraph().list)) {
        lastOldList_ = 0;
        return {};
    }
    if (number == lastOldList_)
        return lastOldId_;
    lastOldList_ = number;
    const RtfOldList& list = oldLists_[number - 1];
    if (!list.isBulleted)
        return lastOldId_ = definitions.addOldList(list);
    const auto [known, isNew] = bullets_.try_emplace(list);
    if (isNew)
        known->second = definitions.addOldList(list);
    return lastOldId_ = known->second;
}

void RtfReading::endParagraph() {
    if (!isIn(Place::Body) || now().isDeleted)
        return;
    buildOnce();
    startSection();
    if (!paragraph().isInTable)
        blocks.endTable(row);
    blocks.endParagraph(paragraph(), look(), oldListNow(), paragraph().isInTable);
}

void RtfReading::endCell() {
    if (!isIn(Place::Body))
        return;
    buildOnce();
    blocks.endCell(paragraph(), look(), oldListNow());
}

void RtfReading::endRow() {
    if (!isIn(Place::Body))
        return;
    if (blocks.hasContent())
        endCell();
    blocks.endRow(row);
}

void RtfReading::forBorders(const std::function<void(RtfBorder&)>& change) {
    const auto isMeant = [&](std::size_t index) { return (border >> index & 1U) != 0; };
    const auto apply = [&](auto& list) {
        for (std::size_t i = 0; i < list.size(); ++i)
            if (isMeant(i))
                change(list[i]);
    };
    if (edges == Edges::Paragraph)
        apply(paragraph().borders);
    else if (edges == Edges::Row)
        apply(row.borders);
    else if (edges == Edges::Cell)
        apply(row.next.borders);
}

} // namespace de
