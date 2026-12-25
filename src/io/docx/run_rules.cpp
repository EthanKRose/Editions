#include "io/base/unicode.h"
#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"
#include "io/docx/property_writers.h"
#include "io/docx/revision_reader.h"

#include <array>
#include <string>
#include <utility>

namespace de {

namespace {

template <std::optional<bool> RunProps::* Field>
constexpr ChildAccess<RunProps> flag{&readFlag<RunProps, Field>, &writeFlag<RunProps, Field>};
template <std::optional<Emu> RunProps::* Field, Emu Unit, Emu Least, Emu Most>
constexpr ChildAccess<RunProps> length{&readLength<RunProps, Field, Unit, Least, Most>,
                                       &writeLength<RunProps, Field, Unit>};

constexpr Emu largestFont = 1638 * emuPerPoint; // SPEC 8.6

// A font of the theme beats the one that is named beside it, which is for programs without themes. Its
// attribute stays.
void readFonts(PropElement& element, RunProps& props) {
    const auto read = [&](std::optional<std::u16string>& font, std::string_view name,
                          std::string_view themeName) {
        font = element.takeText(name);
        const std::u16string_view ofTheme =
            element.part().document.theme.find(element.peek(themeName).value_or(""));
        if (!ofTheme.empty()) {
            element.part().document.countKept(2 * ofTheme.size());
            font = ofTheme;
        }
    };
    read(props.fontAscii, "ascii", "asciiTheme");
    read(props.fontHighAnsi, "hAnsi", "hAnsiTheme");
    read(props.fontEastAsia, "eastAsia", "eastAsiaTheme");
    read(props.fontComplex, "cs", "cstheme");
}

void readUnderline(PropElement& element, RunProps& props) {
    const auto style = element.takeName("val", underlineNames);
    if (style)
        props.underline = Underline{*style, element.takeColor("color").value_or(Color{})};
    element.keepBesideTheme("color");
}

void readColor(PropElement& element, RunProps& props) {
    props.color = element.takeColor("val");
    element.keepBesideTheme("val");
}

void readLanguages(PropElement& element, RunProps& props) {
    const auto read = [&](std::optional<std::string>& language, std::string_view name) {
        if (const auto text = element.take(name))
            language = legalUtf8(*text);
    };
    read(props.language, "val");
    read(props.languageEastAsia, "eastAsia");
    read(props.languageComplex, "bidi");
}

void writeFonts(const RunProps& props, PropDraft& around, std::string_view name) {
    PropDraft& fonts = around.add(name);
    const auto write = [&](const std::optional<std::u16string>& font, std::string_view attribute) {
        if (font)
            fonts.attribute(attribute, toUtf8(*font));
    };
    write(props.fontAscii, "ascii");
    write(props.fontHighAnsi, "hAnsi");
    write(props.fontEastAsia, "eastAsia");
    write(props.fontComplex, "cs");
}

void writeUnderline(const RunProps& props, PropDraft& around, std::string_view name) {
    if (!props.underline)
        return;
    PropDraft& underline = around.add(name);
    underline.attribute("val", nameOf(props.underline->style, underlineNames));
    if (!props.underline->color.automatic)
        underline.attribute("color", hexOf(props.underline->color));
}

void writeColor(const RunProps& props, PropDraft& around, std::string_view name) {
    if (props.color)
        writeValue(around, name, hexOf(*props.color));
}

void writeLanguages(const RunProps& props, PropDraft& around, std::string_view name) {
    PropDraft& languages = around.add(name);
    if (props.language)
        languages.attribute("val", *props.language);
    if (props.languageEastAsia)
        languages.attribute("eastAsia", *props.languageEastAsia);
    if (props.languageComplex)
        languages.attribute("bidi", *props.languageComplex);
}

constexpr std::array rules{
    ChildRule<RunProps>{"ins"}, // these four of a paragraph mark only
    ChildRule<RunProps>{"del"},
    ChildRule<RunProps>{"moveFrom"},
    ChildRule<RunProps>{"moveTo"},
    ChildRule<RunProps>{"rStyle",
                        {&readStyleName<RunProps, &RunProps::style, StyleKind::Character>,
                         &writeId<RunProps, &RunProps::style>}},
    ChildRule<RunProps>{"rFonts", {&readFonts, &writeFonts}},
    ChildRule<RunProps>{"b", flag<&RunProps::bold>},
    ChildRule<RunProps>{"bCs", flag<&RunProps::boldComplex>},
    ChildRule<RunProps>{"i", flag<&RunProps::italic>},
    ChildRule<RunProps>{"iCs", flag<&RunProps::italicComplex>},
    ChildRule<RunProps>{"caps", flag<&RunProps::caps>},
    ChildRule<RunProps>{"smallCaps", flag<&RunProps::smallCaps>},
    ChildRule<RunProps>{"strike", flag<&RunProps::strike>},
    ChildRule<RunProps>{"dstrike", flag<&RunProps::doubleStrike>},
    ChildRule<RunProps>{"outline", {}, false, true},
    ChildRule<RunProps>{"shadow", {}, false, true},
    ChildRule<RunProps>{"emboss", {}, false, true},
    ChildRule<RunProps>{"imprint", {}, false, true},
    ChildRule<RunProps>{"noProof", flag<&RunProps::noSpellCheck>},
    ChildRule<RunProps>{"snapToGrid"},
    ChildRule<RunProps>{"vanish", flag<&RunProps::hidden>},
    ChildRule<RunProps>{"webHidden"},
    ChildRule<RunProps>{"color", {&readColor, &writeColor}},
    ChildRule<RunProps>{"spacing", length<&RunProps::letterSpacing, twip, -longest, longest>},
    ChildRule<RunProps>{"w",
                        {&readCount<RunProps, &RunProps::scalePercent, 1, 600>,
                         &writeCount<RunProps, &RunProps::scalePercent>}},
    ChildRule<RunProps>{"kern", length<&RunProps::kerningFrom, halfPoint, 0, largestFont>},
    ChildRule<RunProps>{"position", length<&RunProps::raise, halfPoint, -largestFont, largestFont>},
    ChildRule<RunProps>{"sz", length<&RunProps::size, halfPoint, emuPerPoint, largestFont>},
    ChildRule<RunProps>{"szCs", length<&RunProps::sizeComplex, halfPoint, emuPerPoint, largestFont>},
    ChildRule<RunProps>{"highlight",
                        {&readName<RunProps, Highlight, &RunProps::highlight, highlightNames>,
                         &writeName<RunProps, Highlight, &RunProps::highlight, highlightNames>}},
    ChildRule<RunProps>{"u", {&readUnderline, &writeUnderline}},
    ChildRule<RunProps>{"effect", {}, false, true},
    ChildRule<RunProps>{"bdr", {}, false, true},
    ChildRule<RunProps>{
        "shd", {&readShading<RunProps, &RunProps::shading>, &writeShading<RunProps, &RunProps::shading>}},
    ChildRule<RunProps>{"fitText", {}, false, true},
    ChildRule<RunProps>{
        "vertAlign",
        {&readName<RunProps, VerticalPosition, &RunProps::verticalPosition, verticalPositionNames>,
         &writeName<RunProps, VerticalPosition, &RunProps::verticalPosition, verticalPositionNames>}},
    ChildRule<RunProps>{"rtl", flag<&RunProps::rightToLeft>},
    ChildRule<RunProps>{"cs"},
    ChildRule<RunProps>{"em", {}, false, true},
    ChildRule<RunProps>{"lang", {&readLanguages, &writeLanguages}},
    ChildRule<RunProps>{"eastAsianLayout", {}, false, true},
    ChildRule<RunProps>{"specVanish"},
    ChildRule<RunProps>{"oMath"},
    ChildRule<RunProps>{"rPrChange"}, // behind elements of other namespaces, such as w14:ligatures
};

} // namespace

std::span<const ChildRule<RunProps>> runRules() { return rules; }

Ref<RunProps> readRunProps(const XmlElement& element, PartReading& part) {
    return readProps(element, part, runRules());
}

RunLook readRunLook(const XmlElement& element, PartReading& part) {
    if (!element)
        return {};
    std::string xml = element.xml();
    const auto known = part.runs.find(xml);
    if (known != part.runs.end())
        return known->second;
    const std::size_t before = part.document.reported;
    RunLook result{readProps(element, part, runRules(), {"rPrChange"}),
                   readChange(element, "rPrChange", part, runRules())};
    if (part.document.reported == before)
        part.runs.emplace(std::move(xml), result);
    return result;
}

} // namespace de
