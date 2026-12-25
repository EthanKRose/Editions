#include "io/docx/prop_element.h"

#include "io/docx/unknown_content.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace de {

namespace {

// A number with a unit behind it, or none.
struct Measure {
    double value = 0;
    std::string_view unit;
};

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Not the functions of the standard library, which depend on the language of the user or cannot read decimals
// everywhere. However many digits there are, the result is finite and is right for all that we allow.
std::optional<Measure> measureOf(std::string_view text) {
    constexpr double most = 1e15;
    constexpr std::string_view spaces = " \t\r\n";
    const std::size_t first = std::min(text.find_first_not_of(spaces), text.size());
    text = text.substr(first, text.find_last_not_of(spaces) + 1 - first);
    const bool isNegative = text.starts_with('-');
    if (isNegative || text.starts_with('+'))
        text.remove_prefix(1);
    double value = 0;
    std::size_t at = 0;
    for (; at < text.size() && isDigit(text[at]); ++at)
        value = std::min(value * 10 + (text[at] - '0'), most);
    std::size_t digits = at;
    if (at < text.size() && text[at] == '.') {
        double unit = 1;
        for (++at; at < text.size() && isDigit(text[at]); ++at, ++digits) {
            unit /= 10;
            value += unit * (text[at] - '0');
        }
    }
    if (digits == 0)
        return {};
    return Measure{isNegative ? -value : value, text.substr(at)};
}

// Of the units that the schema has for lengths. Empty for another one.
std::optional<double> emuPerUnit(std::string_view unit) {
    struct Unit {
        std::string_view name;
        double emu;
    };
    static constexpr std::array units{Unit{"pt", 12700}, Unit{"in", 914400}, Unit{"cm", 360000},
                                      Unit{"mm", 36000}, Unit{"pc", 152400}, Unit{"pi", 152400}};
    const auto found = std::ranges::find(units, unit, &Unit::name);
    return found == units.end() ? std::nullopt : std::optional(found->emu);
}

std::optional<std::uint32_t> hexOf(std::string_view text) {
    std::uint32_t value = 0;
    for (const char c : text) {
        const bool isLetter = (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!isLetter && !isDigit(c))
            return {};
        value =
            value * 16 + static_cast<std::uint32_t>(isDigit(c) ? c - '0' : c - (c >= 'a' ? 'a' : 'A') + 10);
    }
    return value;
}

// The element inside those of the path, such as w:tabs/w:tab[2], which hold nothing else.
OpaqueXml inside(std::string_view path, OpaqueXml kept) {
    std::string prefix = "w";
    const auto bound = [&] { return std::ranges::find(kept.namespaces, prefix, &NamespaceBinding::prefix); };
    while (bound() != kept.namespaces.end() && bound()->uri != wordUri)
        prefix += 'w';
    if (bound() == kept.namespaces.end())
        kept.namespaces.push_back({prefix, std::string(wordUri)});
    while (!path.empty()) {
        const std::size_t start = path.rfind('/') + 1; // 0 if there is none
        std::string_view name = path.substr(start);
        name = name.substr(0, name.find('['));
        name.remove_prefix(2); // w:
        const std::string tag = std::string(prefix).append(":").append(name).append(">");
        kept.xml.insert(0, "<" + tag).append("</").append(tag);
        path = path.substr(0, start == 0 ? 0 : start - 1);
    }
    return kept;
}

} // namespace

std::optional<std::uint32_t> idOf(std::optional<std::string_view> text) {
    const std::optional<Measure> measure = text ? measureOf(*text) : std::nullopt;
    if (!measure || !measure->unit.empty() || measure->value < 0 || measure->value > INT32_MAX)
        return {};
    return static_cast<std::uint32_t>(measure->value);
}

std::optional<bool> flagOf(std::string_view text) {
    if (text == "1" || text == "true" || text == "on")
        return true;
    if (text == "0" || text == "false" || text == "off")
        return false;
    return {};
}

bool isOff(const XmlElement& element) {
    static constexpr std::array<std::string_view, 9> off{"0",    "false", "off",   "none", "nil",
                                                         "lrTb", "lr",    "lr-tb", "top"};
    const auto value = element.attribute(wordUri, "val");
    return value && element.localName() != "lvlPicBulletId" && // whose 0 is an ID
           std::ranges::find(off, *value) != off.end();
}

std::optional<NumberInRange> numberOf(std::string_view text, std::int64_t least, std::int64_t most,
                                      std::int64_t scale) {
    const std::optional<Measure> measure = measureOf(text);
    if (!measure || !measure->unit.empty())
        return {};
    // At most 10^15 in the text and a small scale, so it fits.
    const std::int64_t value = std::llround(measure->value * static_cast<double>(scale));
    return NumberInRange{std::clamp(value, least, most), value >= least && value <= most};
}

PropElement::PropElement(const XmlElement& element, PartReading& part, UnknownProps& unknown,
                         std::string path)
    : element_(element), part_(&part), unknown_(&unknown), path_(std::move(path)) {
    for (const XmlAttribute& attribute : element.attributes())
        attributes_.push_back({attribute});
}

std::optional<std::string_view> PropElement::peek(std::string_view name, std::string_view uri) const {
    const auto found = std::ranges::find_if(attributes_, [&](const Attribute& each) {
        return each.xml.localName == name && each.xml.namespaceUri == uri;
    });
    return found == attributes_.end() ? std::nullopt : std::optional(found->xml.value);
}

std::optional<std::string_view> PropElement::take(std::string_view name, std::string_view uri) {
    std::optional<std::string_view> result;
    for (Attribute& each : attributes_) {
        if (each.xml.localName != name || each.xml.namespaceUri != uri)
            continue;
        if (result && !each.isTaken)
            part_->document.add(LossSeverity::Approximated, LossCode::Repeated, each.xml.name);
        else if (!result)
            result = each.xml.value;
        each.isTaken = true;
    }
    return result;
}

std::optional<bool> PropElement::takeFlag(std::string_view name) {
    const auto text = peek(name);
    const std::optional<bool> value = text ? flagOf(*text) : std::nullopt;
    if (value)
        take(name);
    return value;
}

std::optional<bool> PropElement::takeOnOff() { return peek("val") ? takeFlag("val") : true; }

std::optional<std::u16string> PropElement::takeText(std::string_view name) {
    const auto text = take(name);
    return text ? std::optional(legalUtf16(*text)) : std::nullopt;
}

std::optional<std::int64_t> PropElement::takeNumber(std::string_view name, std::int64_t least,
                                                    std::int64_t most) {
    const auto text = peek(name);
    const auto value = text ? numberOf(*text, least, most) : std::nullopt;
    if (!value)
        return {};
    take(name);
    if (!value->isInRange)
        part_->document.add(LossSeverity::Approximated, LossCode::OutOfRange,
                            std::string(element_.name()) + " " + std::string(name));
    return value->value;
}

std::optional<Emu> PropElement::takeLength(std::string_view name, Emu unit, Emu least, Emu most) {
    const auto text = peek(name);
    const std::optional<Measure> measure = text ? measureOf(*text) : std::nullopt;
    const std::optional<double> emu =
        !measure || measure->unit.empty() ? static_cast<double>(unit) : emuPerUnit(measure->unit);
    if (!measure || !emu)
        return {};
    take(name);
    const double value = measure->value * *emu;
    const double kept = std::clamp(value, static_cast<double>(least), static_cast<double>(most));
    if (std::abs(value - kept) >= 0.5)
        part_->document.add(LossSeverity::Approximated, LossCode::OutOfRange,
                            std::string(element_.name()) + " " + std::string(name));
    return std::llround(kept);
}

std::optional<TableWidth> PropElement::takeWidth() {
    constexpr std::int64_t fiftieths = 50;         // of a percent
    constexpr std::int64_t most = 600 * fiftieths; // that the schema allows for a table
    const auto text = peek("w").value_or("0");
    TableWidth result;
    if (text.ends_with('%')) {
        const auto measure = measureOf(text);
        if (!measure || measure->unit != "%")
            return {};
        take("w");
        take("type");
        result.kind = WidthKind::Percent;
        result.value = std::llround(std::clamp(measure->value * fiftieths, 0.0, static_cast<double>(most)));
        return result;
    }
    const auto kind = peek("type") ? takeName("type", widthKindNames) : WidthKind::Length;
    if (!kind)
        return {};
    result.kind = *kind;
    if (*kind == WidthKind::Percent)
        result.value = takeNumber("w", 0, most).value_or(0);
    else if (*kind == WidthKind::Length)
        result.value = takeLength("w", emuPerTwip, 0, Emu{22} * 914400).value_or(0);
    else
        take("w"); // which says nothing then
    return result;
}

std::optional<Color> PropElement::takeColor(std::string_view name) {
    const auto text = peek(name);
    if (!text)
        return {};
    const auto rgb = text->size() == 6 ? hexOf(*text) : std::nullopt;
    if (!rgb && *text != "auto")
        return {};
    take(name);
    return rgb ? Color{false, *rgb} : Color{};
}

void PropElement::reportNearest(std::string_view name) {
    part_->document.add(LossSeverity::Approximated, LossCode::UnsupportedValue,
                        std::string(element_.name()) + " " + std::string(name) + "=" +
                            std::string(peek(name).value_or("")));
}

void PropElement::keepBeside(std::string_view name, std::initializer_list<std::string_view> others) {
    if (std::ranges::none_of(others, [&](std::string_view other) { return peek(other).has_value(); }))
        return;
    for (Attribute& each : attributes_)
        if (each.xml.localName == name && each.xml.namespaceUri == wordUri)
            each.isTaken = false;
}

void PropElement::keepBesideTheme(std::string_view name, std::string_view kind) {
    if (kind == "Fill")
        keepBeside(name, {"themeFill", "themeFillTint", "themeFillShade"});
    else
        keepBeside(name, {"themeColor", "themeTint", "themeShade"});
}

std::string PropElement::pathOf(std::string_view child, std::size_t position, std::size_t count) const {
    std::string result = path_.empty() ? "w:" : path_ + "/w:";
    result += child;
    return position == 0 ? result
                         : result + "[" + std::to_string(position) + " of " + std::to_string(count) + "]";
}

void PropElement::addKept(const XmlElement& element, std::string_view path) {
    part_->document.countKept(2 * path.size() + (path.empty() ? 0 : wordUri.size())); // see inside()
    OpaqueXml kept = opaqueOf(element, *part_);
    unknown_->elements.push_back(path.empty() ? std::move(kept) : inside(path, std::move(kept)));
}

void PropElement::keepChild(const XmlElement& child) {
    if (!isPassing(child))
        addKept(child, path_);
}

void PropElement::keep() {
    const std::size_t parent = path_.rfind('/');
    addKept(element_,
            parent == std::string::npos ? std::string_view{} : std::string_view(path_).substr(0, parent));
    isDone_ = true;
}

const XmlElement& PropElement::handOver() {
    isDone_ = true;
    return element_;
}

void PropElement::finish() {
    if (isDone_)
        return;
    isDone_ = true;
    if (!areChildrenRead_)
        for (XmlElement child = element_.firstChild(); child; child = child.next())
            keepChild(child);
    for (const Attribute& each : attributes_)
        if (!each.isTaken && !isPassing(each.xml)) {
            part_->document.countKept(sizeof(UnknownAttribute) + path_.size() + each.xml.name.size() +
                                      each.xml.value.size() + each.xml.namespaceUri.size());
            unknown_->attributes.push_back({path_, std::string(each.xml.name), legalUtf8(each.xml.value),
                                            std::string(each.xml.namespaceUri)});
        }
}

} // namespace de
