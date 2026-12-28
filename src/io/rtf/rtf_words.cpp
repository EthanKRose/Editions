#include "io/rtf/rtf_words.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>

namespace de {

using namespace rtf;

namespace {

void nothing(R& /*r*/, N /*n*/) {}
void skip(R& r, N /*n*/) { r.skipGroup(); }
// Text that comes twice: for old programs, which is left out, and then in Unicode, behind \ud.
void startTwice(R& r, N /*n*/) {
    RtfLexer ahead = r.lexer;
    if (ahead.next().kind != RtfToken::Kind::Open)
        return;
    r.lexer = ahead;
    r.states.push_back(r.now());
    r.now().isFirst = r.now().opensField = false;
    r.skipGroup();
}
// What is in the file for other programs, or says nothing about the document.
constexpr std::array silent{"info",
                            "listtext",
                            "nonshppict",
                            "themedata",
                            "colorschememapping",
                            "latentstyles",
                            "datastore",
                            "rsidtbl",
                            "xmlnstbl",
                            "mmathPr",
                            "wgrffmtfilter",
                            "expandedcolortbl",
                            "revtbl",
                            "panose",
                            "falt",
                            "fname",
                            "fontemb",
                            "keycode",
                            "pnseclvl",
                            "bkmkend",
                            "datafield",
                            "blipuid",
                            "objclass",
                            "objname",
                            "objdata",
                            "objalias",
                            "objsect",
                            "userprops",
                            "pgdsctbl",
                            "pgdscno",
                            "docvar",
                            "ftnsep",
                            "ftnsepc",
                            "ftncn",
                            "aftnsep",
                            "aftnsepc",
                            "aftncn",
                            "xe",
                            "tc",
                            "tcn",
                            "rxe",
                            "txe",
                            "levelnumbers",
                            "levelmarker",
                            "listname",
                            "liststylename",
                            "listpicture",
                            "nesttableprops",
                            "filetbl",
                            "template",
                            "private",
                            "passwordhash",
                            "defchpstyle",
                            "atnid",
                            "atnauthor",
                            "atndate",
                            "atnref",
                            "atntime",
                            "atnicn",
                            "atnparent",
                            "atrfstart",
                            "atrfend",
                            "comment",
                            "formfield",
                            "protusertbl",
                            "generatorversion",
                            "oldcprops",
                            "oldpprops",
                            "oldtprops",
                            "oldsprops",
                            "writereservhash",
                            "background"};

template <unsigned what> void lose(R& r, N /*n*/) {
    constexpr std::array<std::u16string_view, 5> names{u"headers and footers", u"notes", u"comments",
                                                       u"drawings", u"tracked changes, which are accepted"};
    r.lose(names[what]);
    if (what < 4)
        r.skipGroup();
}
enum : std::uint8_t { Headers, Notes, Comments, Drawings, Changes };

// ---- Fields and pictures ---------------------------------------------------------------------------------

void startField(R& r, N /*n*/) {
    if (r.now().opensField || !(r.isIn(Place::Body) || r.isIn(Place::FieldCode)))
        return;
    r.fields.emplace_back();
    r.now().field = r.fields.size();
    r.now().opensField = true;
}
void startCode(R& r, N /*n*/) {
    if (r.now().field == 0)
        r.skipGroup();
    else if (r.isIn(Place::Body))
        r.enter(Place::FieldCode);
}
void startResult(R& r, N /*n*/) {
    if (r.now().field > 0 && r.fields[r.now().field - 1].link > 0)
        r.now().link = r.fields[r.now().field - 1].link;
}

void startPicture(R& r, N /*n*/) {
    if (!r.isIn(Place::Body)) {
        r.skipGroup();
        return;
    }
    r.enter(Place::Picture);
    r.picture = {};
}
template <int RtfPicture::* value, int least, int most> void pictureNumber(R& r, N n) {
    r.picture.*value = r.inRange(n.value_or(0), least, most);
}
void takeBytes(R& r, N n) {
    const auto wanted = static_cast<std::size_t>(std::max(n.value_or(0), 0));
    const std::string_view bytes = r.lexer.take(wanted);
    if (r.isIn(Place::Picture))
        for (const char each : bytes)
            r.picture.bytes.push_back(static_cast<std::byte>(each));
}

void lostObject(R& r, N /*n*/) {
    if (r.isIn(Place::Body))
        r.lose(u"embedded objects");
}

template <std::optional<Emu> SectionProps::* value, int least> void pageNumber(R& r, N n) {
    if (!r.isNewSection)
        r.pageSaid.*value = fromTwips(r.inRange(n.value_or(0), least, mostTwips));
}

template <int number> void setCodePage(R& r, N /*n*/) { r.codePage = number; }

RtfWords allWords() {
    constexpr int mostWidth = mostTwips * 10;
    RtfWords words{
        // The file.
        {"bin", takeBytes},
        {"ansi", setCodePage<1252>},
        {"mac", setCodePage<10000>},
        {"pc", setCodePage<437>},
        {"pca", setCodePage<850>},
        {"ansicpg", [](R& r, N n) { r.codePage = n.value_or(1252); }},
        {"cocoartf", [](R& r, N /*n*/) { r.isFromMac = true; }},
        {"generator", enter<Place::Generator>},
        {"uc", [](R& r, N n) { r.now().replaced = static_cast<std::size_t>(std::max(n.value_or(1), 0)); }},
        {"deff", [](R& r, N n) { r.plain.font = r.look().font = n.value_or(0); }},
        {"paperw", pageNumber<&SectionProps::pageWidth, 144>},
        {"paperh", pageNumber<&SectionProps::pageHeight, 144>},
        {"margl", pageNumber<&SectionProps::marginLeft, 0>},
        {"margr", pageNumber<&SectionProps::marginRight, 0>},
        {"margt", pageNumber<&SectionProps::marginTop, -mostTwips>},
        {"margb", pageNumber<&SectionProps::marginBottom, -mostTwips>},
        {"gutter", pageNumber<&SectionProps::gutter, 0>},
        {"headery", pageNumber<&SectionProps::marginHeader, 0>},
        {"footery", pageNumber<&SectionProps::marginFooter, 0>},
        {"pgwsxn", pageNumber<&SectionProps::pageWidth, 144>},
        {"pghsxn", pageNumber<&SectionProps::pageHeight, 144>},
        {"marglsxn", pageNumber<&SectionProps::marginLeft, 0>},
        {"margrsxn", pageNumber<&SectionProps::marginRight, 0>},
        {"margtsxn", pageNumber<&SectionProps::marginTop, -mostTwips>},
        {"margbsxn", pageNumber<&SectionProps::marginBottom, -mostTwips>},
        {"landscape", [](R& r, N /*n*/) { r.pageSaid.landscape = true; }},
        {"lndscpsxn",
         [](R& r, N /*n*/) {
             if (!r.isNewSection)
                 r.pageSaid.landscape = true;
         }},
        {"deftab", [](R& r, N n) { r.tabDistance = fromTwips(r.inRange(n.value_or(720), 1, mostTwips)); }},
        {"upr", startTwice},
        {"ud", nothing},
        // Fields and links.
        {"field", startField},
        {"fldinst", startCode},
        {"fldrslt", startResult},
        // Pictures.
        {"pict", startPicture},
        {"picwgoal", pictureNumber<&RtfPicture::goalWidth, 0, mostWidth>},
        {"pichgoal", pictureNumber<&RtfPicture::goalHeight, 0, mostWidth>},
        {"picscalex", pictureNumber<&RtfPicture::scaleX, 1, 10000>},
        {"picscaley", pictureNumber<&RtfPicture::scaleY, 1, 10000>},
        {"piccropl", pictureNumber<&RtfPicture::cropLeft, -mostWidth, mostWidth>},
        {"piccropr", pictureNumber<&RtfPicture::cropRight, -mostWidth, mostWidth>},
        {"piccropt", pictureNumber<&RtfPicture::cropTop, -mostWidth, mostWidth>},
        {"piccropb", pictureNumber<&RtfPicture::cropBottom, -mostWidth, mostWidth>},
        {"picprop", enter<Place::Nowhere>},
        {"sn", enter<Place::PropertyName>},
        {"sv", enter<Place::PropertyValue>},
        {"shppict", nothing},
        // What is lost.
        {"header", lose<Headers>},
        {"headerl", lose<Headers>},
        {"headerr", lose<Headers>},
        {"headerf", lose<Headers>},
        {"footer", lose<Headers>},
        {"footerl", lose<Headers>},
        {"footerr", lose<Headers>},
        {"footerf", lose<Headers>},
        {"revised", lose<Changes>},
        {"footnote", lose<Notes>},
        {"annotation", lose<Comments>},
        {"shp", lose<Drawings>},
        {"shpgrp", lose<Drawings>},
        {"do", lose<Drawings>},
        {"object", lostObject},
        {"bkmkstart", enter<Place::Bookmark>},
    };
    for (const std::string_view each : silent)
        words.emplace(each, skip);
    addTextWords(words);
    addTableWords(words);
    addDefinitionWords(words);
    return words;
}

} // namespace

const std::unordered_map<std::string_view, RtfWord>& rtfWords() {
    static const RtfWords words = allWords();
    return words;
}

} // namespace de
