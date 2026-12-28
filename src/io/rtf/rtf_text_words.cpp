#include "io/rtf/rtf_words.h"

#include "io/rtf/rtf_names.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace de {

using namespace rtf;

namespace {

template <LookField field> void lookFlag(R& r, N n) {
    r.look().said.set(field);
    r.look().flags.set(field, n.value_or(1) != 0);
}
template <LookField field, int RtfLook::* value, int least, int most, int without = 0>
void lookNumber(R& r, N n) {
    r.look().said.set(field);
    r.look().*value = r.inRange(n.value_or(without), least, most);
}
template <ParagraphField field, bool isOn = true> void paragraphFlag(R& r, N n) {
    r.paragraph().said.set(field);
    r.paragraph().flags.set(field, isOn && n.value_or(1) != 0);
}
template <ParagraphField field, int RtfParagraph::* value, int least = -mostTwips, int most = mostTwips>
void paragraphNumber(R& r, N n) {
    r.paragraph().said.set(field);
    r.paragraph().*value = r.inRange(n.value_or(0), least, most);
}
template <Alignment value> void align(R& r, N /*n*/) {
    r.paragraph().said.set(ParagraphField::Alignment);
    r.paragraph().alignment = value;
}
template <VerticalPosition position> void raise(R& r, N /*n*/) {
    r.look().said.set(LookField::Vertical);
    r.look().vertical = position;
}

// ---- Characters ------------------------------------------------------------------------------------------

void setFont(R& r, N n) {
    const int number = n.value_or(0);
    if (r.isIn(Place::Fonts)) {
        r.fontNow = number;
        r.budget.spend(sizeof(RtfFont));
        r.definitions.fonts[number] = {};
        r.collected.clear();
        return;
    }
    RtfLook& look = r.look();
    if (r.now().script == R::Script::East) {
        look.said.set(LookField::EastFont);
        look.eastFont = number;
        return;
    }
    look.said.set(LookField::Font);
    look.said.set(LookField::HighFont, false);
    look.font = number;
}

void setAssociatedFont(R& r, N n) {
    RtfLook& look = r.look();
    const int number = n.value_or(0);
    switch (r.now().script) {
    case R::Script::Other:
        look.said.set(LookField::OtherFont);
        look.otherFont = number;
        break;
    case R::Script::Ascii: {
        const int high = look.said.has(LookField::HighFont) ? look.highFont : look.font;
        look.said.set(LookField::Font);
        look.said.set(LookField::HighFont);
        look.font = number;
        look.highFont = high;
        break;
    }
    case R::Script::High:
        look.said.set(LookField::HighFont);
        look.highFont = number;
        break;
    case R::Script::East:
        look.said.set(LookField::EastFont);
        look.eastFont = number;
        break;
    }
}

template <R::Script script> void about(R& r, N /*n*/) { r.now().script = script; }
template <bool isRightToLeft> void direction(R& r, N /*n*/) {
    r.now().script = R::Script::Other;
    r.look().said.set(LookField::RightToLeft);
    r.look().flags.set(LookField::RightToLeft, isRightToLeft);
}

void setPlain(R& r, N /*n*/) {
    if (r.isIn(Place::Style))
        return;
    r.look() = r.plain;
    r.now().script = R::Script::Other;
}

template <LookField field, int RtfLook::* value> void setLanguage(R& r, N n) {
    r.look().said.set(field);
    r.look().*value = n.value_or(0);
}
template <LookField field, int RtfLook::* value> void setDefaultLanguage(R& r, N n) {
    for (RtfLook* const each : {&r.look(), &r.plain}) {
        each->said.set(field);
        each->*value = n.value_or(0);
    }
}

template <std::size_t index> void underline(R& r, N n) {
    r.look().said.set(LookField::Underline);
    r.look().underline = n.value_or(1) == 0 ? UnderlineStyle::None : underlineWords[index].value;
}
template <int RtfShade::* value, int most> void shadeLook(R& r, N n) {
    r.look().said.set(LookField::Shade);
    r.look().shade.*value = std::clamp(n.value_or(0), 0, most);
}
template <int sign> void shift(R& r, N n) {
    r.look().said.set(LookField::Raise);
    r.look().raise = sign * r.inRange(n.value_or(6), -mostHalfPoints, mostHalfPoints);
}

void addUnicode(R& r, N n) {
    if (n)
        r.addUnit(static_cast<char16_t>(static_cast<unsigned>(*n) & 0xFFFFU));
}

template <std::size_t index> void character(R& r, N /*n*/) {
    r.addText(std::u16string_view(&characterWords[index].value, 1));
}

template <BreakKind kind> void addBreak(R& r, N /*n*/) {
    r.addObject(std::make_shared<const Break>(Break{kind}));
}

// ---- Paragraphs ------------------------------------------------------------------------------------------

void startParagraph(R& r, N /*n*/) {
    if (r.isIn(Place::Style))
        return;
    r.paragraph() = {};
    r.tab = {};
}

void setLines(R& r, N n) {
    r.paragraph().said.set(ParagraphField::Line);
    // Some programs write a large number for none.
    r.paragraph().line = n.value_or(0) == 1000 ? 0 : r.inRange(n.value_or(0), -mostTwips, mostTwips);
}
void setLineRule(R& r, N n) { r.paragraph().isLineMultiple = n.value_or(1) != 0; }

template <TabKind kind> void tabKind(R& r, N /*n*/) { r.tab.kind = kind; }
template <std::size_t index> void tabLeader(R& r, N /*n*/) { r.tab.leader = tabLeaderWords[index].value; }
void addTab(R& r, N n) {
    constexpr std::size_t mostTabs = 100; // Word takes 64
    TabStop stop = std::exchange(r.tab, {});
    stop.position = fromTwips(r.inRange(n.value_or(0), -mostTwips, mostTwips));
    const std::vector<TabStop>& old = *r.paragraph().tabs.stops;
    r.paragraph().said.set(ParagraphField::Tabs);
    const auto place = std::ranges::lower_bound(old, stop.position, {}, &TabStop::position);
    const bool isThere = place != old.end() && place->position == stop.position;
    if (old.size() >= mostTabs && !isThere)
        return;
    std::vector<TabStop> tabs(old.begin(), place);
    tabs.push_back(stop);
    tabs.insert(tabs.end(), place + (isThere ? 1 : 0), old.end());
    r.paragraph().tabs.stops = std::make_shared<const std::vector<TabStop>>(std::move(tabs));
}
void addBarTab(R& r, N n) {
    r.tab.kind = TabKind::Bar;
    addTab(r, n);
}

template <int RtfShade::* value, int most> void shadeParagraph(R& r, N n) {
    r.paragraph().said.set(ParagraphField::Shade);
    r.paragraph().shade.*value = std::clamp(n.value_or(0), 0, most);
}

template <unsigned bits> void paragraphBorder(R& r, N /*n*/) {
    r.edges = R::Edges::Paragraph;
    r.border = bits;
    for (unsigned i = 0; i < r.paragraph().borders.size(); ++i)
        if ((bits >> i & 1U) != 0) {
            r.paragraph().borders[i] = {};
            r.paragraph().said.set(
                static_cast<ParagraphField>(static_cast<std::uint32_t>(ParagraphField::BorderTop) << i));
        }
}
void otherBorder(R& r, N /*n*/) { r.edges = R::Edges::None; }

template <std::size_t index> void borderStyle(R& r, N /*n*/) {
    constexpr int usual = 15;
    r.forBorders([](RtfBorder& each) {
        each.style = borderWords[index].value;
        if (each.width == 0)
            each.width = usual;
    });
}
template <int RtfBorder::* value, int most> void borderNumber(R& r, N n) {
    const int number = std::clamp(n.value_or(0), 0, most);
    r.forBorders([number](RtfBorder& each) { each.*value = number; });
}

void startSection(R& r, N /*n*/) {
    if (!r.isIn(Place::Body))
        return;
    if (r.blocks.hasContent())
        r.endParagraph();
    r.isNewSection = r.isNewPage = true;
}
template <bool isNewPage> void sectionStart(R& r, N /*n*/) { r.isNewPage = isNewPage; }

// A word for each value of a table of names.
template <std::size_t i> struct UnderlineWord {
    static void run(R& r, N n) { underline<i>(r, n); }
};
template <std::size_t i> struct BorderWord {
    static void run(R& r, N n) { borderStyle<i>(r, n); }
};
template <std::size_t i> struct LeaderWord {
    static void run(R& r, N n) { tabLeader<i>(r, n); }
};
template <std::size_t i> struct TabKindWord {
    static void run(R& r, N n) { tabKind<tabKindWords[i].value>(r, n); }
};
template <std::size_t i> struct CharacterWord {
    static void run(R& r, N n) { character<i>(r, n); }
};

} // namespace

void addTextWords(RtfWords& words) {
    words.insert({
        {"plain", setPlain},
        {"f", setFont},
        {"af", setAssociatedFont},
        {"loch", about<R::Script::Ascii>},
        {"hich", about<R::Script::High>},
        {"dbch", about<R::Script::East>},
        {"rtlch", direction<true>},
        {"ltrch", direction<false>},
        {"fs", lookNumber<LookField::Size, &RtfLook::size, 2, mostHalfPoints, 24>},
        {"afs", lookNumber<LookField::OtherSize, &RtfLook::otherSize, 2, mostHalfPoints, 24>},
        {"b", lookFlag<LookField::Bold>},
        {"ab", lookFlag<LookField::OtherBold>},
        {"i", lookFlag<LookField::Italic>},
        {"ai", lookFlag<LookField::OtherItalic>},
        {"caps", lookFlag<LookField::Caps>},
        {"scaps", lookFlag<LookField::SmallCaps>},
        {"strike", lookFlag<LookField::Strike>},
        {"striked", lookFlag<LookField::DoubleStrike>},
        {"v", lookFlag<LookField::Hidden>},
        {"noproof", lookFlag<LookField::NoProof>},
        {"cf", lookNumber<LookField::Color, &RtfLook::color, 0, mostStart>},
        {"ulc", lookNumber<LookField::UnderlineColor, &RtfLook::underlineColor, 0, mostStart>},
        {"highlight", lookNumber<LookField::Highlight, &RtfLook::highlight, 0, mostStart>},
        {"cb", shadeLook<&RtfShade::fill, mostStart>},
        {"chcbpat", shadeLook<&RtfShade::fill, mostStart>},
        {"chcfpat", shadeLook<&RtfShade::color, mostStart>},
        {"chshdng", shadeLook<&RtfShade::percent, 10000>},
        {"chbrdr", otherBorder},
        {"super", raise<VerticalPosition::Superscript>},
        {"sub", raise<VerticalPosition::Subscript>},
        {"nosupersub", raise<VerticalPosition::Baseline>},
        {"up", shift<1>},
        {"dn", shift<-1>},
        {"expndtw", lookNumber<LookField::Spacing, &RtfLook::spacing, -mostTwips, mostTwips>},
        {"expnd",
         [](R& r, N n) {
             r.look().said.set(LookField::Spacing);
             r.look().spacing = 5 * r.inRange(n.value_or(0), -mostTwips / 5, mostTwips / 5);
         }},
        {"kerning", lookNumber<LookField::Kerning, &RtfLook::kerning, 0, mostHalfPoints>},
        {"charscalex", lookNumber<LookField::Scale, &RtfLook::scale, 1, 600, 100>},
        {"lang", setLanguage<LookField::Language, &RtfLook::language>},
        {"langfe", setLanguage<LookField::EastLanguage, &RtfLook::eastLanguage>},
        {"alang", setLanguage<LookField::OtherLanguage, &RtfLook::otherLanguage>},
        {"deleted", [](R& r, N n) { r.now().isDeleted = n.value_or(1) != 0; }},
        {"u", addUnicode},
        {"deflang", setDefaultLanguage<LookField::Language, &RtfLook::language>},
        {"deflangfe", setDefaultLanguage<LookField::EastLanguage, &RtfLook::eastLanguage>},
        {"adeflang", setDefaultLanguage<LookField::OtherLanguage, &RtfLook::otherLanguage>},
        {"par", [](R& r, N /*n*/) { r.endParagraph(); }},
        {"page", addBreak<BreakKind::Page>},
        {"column", addBreak<BreakKind::Column>},
        {"sect", startSection},
        {"sectd", sectionStart<true>},
        {"sbknone", sectionStart<false>},
        {"sbkcol", sectionStart<false>},
        {"cols",
         [](R& r, N n) {
             if (n.value_or(1) > 1)
                 r.lose(u"columns");
         }},
        {"pard", startParagraph},
        {"ql", align<Alignment::Start>},
        {"qr", align<Alignment::End>},
        {"qc", align<Alignment::Center>},
        {"qj", align<Alignment::Justify>},
        {"qd", align<Alignment::Distribute>},
        {"li", paragraphNumber<ParagraphField::Left, &RtfParagraph::left>},
        {"ri", paragraphNumber<ParagraphField::Right, &RtfParagraph::right>},
        {"lin", paragraphNumber<ParagraphField::Start, &RtfParagraph::start>},
        {"rin", paragraphNumber<ParagraphField::End, &RtfParagraph::end>},
        {"fi", paragraphNumber<ParagraphField::First, &RtfParagraph::first>},
        {"sb", paragraphNumber<ParagraphField::Before, &RtfParagraph::before, 0>},
        {"sa", paragraphNumber<ParagraphField::After, &RtfParagraph::after, 0>},
        {"sbauto", paragraphFlag<ParagraphField::AutoBefore>},
        {"saauto", paragraphFlag<ParagraphField::AutoAfter>},
        {"contextualspace", paragraphFlag<ParagraphField::Contextual>},
        {"sl", setLines},
        {"slmult", setLineRule},
        {"keepn", paragraphFlag<ParagraphField::KeepWithNext>},
        {"keep", paragraphFlag<ParagraphField::KeepTogether>},
        {"pagebb", paragraphFlag<ParagraphField::PageBreak>},
        {"widctlpar", paragraphFlag<ParagraphField::Widows>},
        {"nowidctlpar", paragraphFlag<ParagraphField::Widows, false>},
        {"rtlpar", paragraphFlag<ParagraphField::RightToLeft>},
        {"ltrpar", paragraphFlag<ParagraphField::RightToLeft, false>},
        {"outlinelevel", paragraphNumber<ParagraphField::Outline, &RtfParagraph::outline, 0, 9>},
        {"ilvl", paragraphNumber<ParagraphField::Level, &RtfParagraph::level, 0, 8>},
        {"cbpat", shadeParagraph<&RtfShade::fill, mostStart>},
        {"cfpat", shadeParagraph<&RtfShade::color, mostStart>},
        {"shading", shadeParagraph<&RtfShade::percent, 10000>},
        {"tx", addTab},
        {"tb", addBarTab},
        {"brdrt", paragraphBorder<0b00001>},
        {"brdrb", paragraphBorder<0b00010>},
        {"brdrl", paragraphBorder<0b00100>},
        {"brdrr", paragraphBorder<0b01000>},
        {"brdrbtw", paragraphBorder<0b10000>},
        {"box", paragraphBorder<0b01111>},
        {"brdrw", borderNumber<&RtfBorder::width, 240>},
        {"brsp", borderNumber<&RtfBorder::space, 620>},
        {"brdrcf", borderNumber<&RtfBorder::color, mostStart>},
    });
    addAll<UnderlineWord>(words, underlineWords, std::make_index_sequence<underlineWords.size()>{});
    addAll<BorderWord>(words, borderWords, std::make_index_sequence<borderWords.size()>{});
    addAll<LeaderWord>(words, tabLeaderWords, std::make_index_sequence<tabLeaderWords.size()>{});
    addAll<TabKindWord>(words, tabKindWords, std::make_index_sequence<tabKindWords.size()>{});
    addAll<CharacterWord>(words, characterWords, std::make_index_sequence<characterWords.size()>{});
}

} // namespace de
