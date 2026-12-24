#include "io/docx/property_readers.h"
#include "io/docx/property_rules.h"

#include <array>
#include <memory>

namespace de {

namespace {

template <std::optional<bool> RunProps::* Field> constexpr auto flag = &readFlag<RunProps, Field>;
template <std::optional<Emu> RunProps::* Field, Emu Unit, Emu Least, Emu Most>
constexpr auto length = &readLength<RunProps, Field, Unit, Least, Most>;

constexpr Emu largestFont = 1638 * emuPerPoint; // SPEC 8.6

// A font of the theme beats the one that is named beside it, which is for programs without themes. Its
// attribute stays.
void readFonts(PropElement& element, RunProps& props) {
    const auto read = [&](std::optional<std::u16string>& font, std::string_view name,
                          std::string_view themeName) {
        font = element.takeText(name);
        const std::u16string_view ofTheme =
            element.part().document.theme.find(element.peek(themeName).value_or(""));
        if (!ofTheme.empty())
            font = ofTheme;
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
}

void readColor(PropElement& element, RunProps& props) { props.color = element.takeColor("val"); }

void readLanguages(PropElement& element, RunProps& props) {
    const auto read = [&](std::optional<std::string>& language, std::string_view name) {
        if (const auto text = element.take(name))
            language = legalUtf8(*text);
    };
    read(props.language, "val");
    read(props.languageEastAsia, "eastAsia");
    read(props.languageComplex, "bidi");
}

constexpr std::array rules{
    ChildRule<RunProps>{"ins"}, // these four of a paragraph mark only
    ChildRule<RunProps>{"del"},
    ChildRule<RunProps>{"moveFrom"},
    ChildRule<RunProps>{"moveTo"},
    ChildRule<RunProps>{"rStyle", &readStyleName<RunProps, &RunProps::style, StyleKind::Character>},
    ChildRule<RunProps>{"rFonts", &readFonts},
    ChildRule<RunProps>{"b", flag<&RunProps::bold>},
    ChildRule<RunProps>{"bCs", flag<&RunProps::boldComplex>},
    ChildRule<RunProps>{"i", flag<&RunProps::italic>},
    ChildRule<RunProps>{"iCs", flag<&RunProps::italicComplex>},
    ChildRule<RunProps>{"caps", flag<&RunProps::caps>},
    ChildRule<RunProps>{"smallCaps", flag<&RunProps::smallCaps>},
    ChildRule<RunProps>{"strike", flag<&RunProps::strike>},
    ChildRule<RunProps>{"dstrike", flag<&RunProps::doubleStrike>},
    ChildRule<RunProps>{"outline"},
    ChildRule<RunProps>{"shadow"},
    ChildRule<RunProps>{"emboss"},
    ChildRule<RunProps>{"imprint"},
    ChildRule<RunProps>{"noProof", flag<&RunProps::noSpellCheck>},
    ChildRule<RunProps>{"snapToGrid"},
    ChildRule<RunProps>{"vanish", flag<&RunProps::hidden>},
    ChildRule<RunProps>{"webHidden"},
    ChildRule<RunProps>{"color", &readColor},
    ChildRule<RunProps>{"spacing", length<&RunProps::letterSpacing, twip, -longest, longest>},
    ChildRule<RunProps>{"w", &readCount<RunProps, &RunProps::scalePercent, 1, 600>},
    ChildRule<RunProps>{"kern", length<&RunProps::kerningFrom, halfPoint, 0, largestFont>},
    ChildRule<RunProps>{"position", length<&RunProps::raise, halfPoint, -largestFont, largestFont>},
    ChildRule<RunProps>{"sz", length<&RunProps::size, halfPoint, emuPerPoint, largestFont>},
    ChildRule<RunProps>{"szCs", length<&RunProps::sizeComplex, halfPoint, emuPerPoint, largestFont>},
    ChildRule<RunProps>{"highlight", &readName<RunProps, Highlight, &RunProps::highlight, highlightNames>},
    ChildRule<RunProps>{"u", &readUnderline},
    ChildRule<RunProps>{"effect"},
    ChildRule<RunProps>{"bdr"},
    ChildRule<RunProps>{"shd", &readShading<RunProps, &RunProps::shading>},
    ChildRule<RunProps>{"fitText"},
    ChildRule<RunProps>{
        "vertAlign",
        &readName<RunProps, VerticalPosition, &RunProps::verticalPosition, verticalPositionNames>},
    ChildRule<RunProps>{"rtl", flag<&RunProps::rightToLeft>},
    ChildRule<RunProps>{"cs"},
    ChildRule<RunProps>{"em"},
    ChildRule<RunProps>{"lang", &readLanguages},
    ChildRule<RunProps>{"eastAsianLayout"},
    ChildRule<RunProps>{"specVanish"},
    ChildRule<RunProps>{"oMath"},
    ChildRule<RunProps>{"rPrChange"}, // behind elements of other namespaces, such as w14:ligatures
};

} // namespace

std::span<const ChildRule<RunProps>> runRules() { return rules; }

RunProps readRunProps(const XmlElement& element, PartReading& part) {
    RunProps result;
    PropElement all(element, part, result.unknown);
    all.children(runRules(), result);
    all.finish();
    return result;
}

Ref<RunProps> sharedRunProps(const XmlElement& element, PartReading& part) {
    if (!element)
        return emptyOf<RunProps>();
    std::string xml = element.xml();
    const auto known = part.runs.find(xml);
    if (known != part.runs.end())
        return known->second;
    const std::size_t before = part.document.reported;
    auto result = std::make_shared<const RunProps>(readRunProps(element, part));
    if (part.document.reported == before)
        part.runs.emplace(std::move(xml), result);
    return result;
}

} // namespace de
