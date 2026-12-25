#pragma once

#include "core/base/units.h"
#include "core/model/opaque.h"
#include "core/model/properties.h"
#include "io/docx/docx_reading.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"
#include "io/docx/xml.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace de {

class PropElement;

// A whole number that is not negative, such as an ID. Nothing for anything else, also for one above 2^31 - 1.
std::optional<std::uint32_t> idOf(std::optional<std::string_view> text);

// "1", "true" or "on", and their opposites. Nothing for anything else.
std::optional<bool> flagOf(std::string_view text);

// A number without a unit, times `scale`, as the nearest whole one in the range.
struct NumberInRange {
    std::int64_t value = 0;
    bool isInRange = true; // it was there already
};
std::optional<NumberInRange> numberOf(std::string_view text, std::int64_t least, std::int64_t most,
                                      std::int64_t scale = 1);

class PropDraft; // prop_draft.h

// Both directions of one child. Null: the model has none, or somebody else takes care of it.
template <class P> struct ChildAccess {
    // Takes what the model has a place for out of the element and into the properties.
    void (*read)(PropElement& element, P& props) = nullptr;
    // Adds the child of this name to the element around it, if the properties say anything for it.
    void (*write)(const P& props, PropDraft& around, std::string_view name) = nullptr;
};

// One child, in the namespace of WordprocessingML, that an element may have. A list of them is in the order
// that the schema asks for (ECMA-376 part 1, annex A.1, and part 4 for "left" and "right"), so it is also the
// order for writing. It has all children that the schema knows.
template <class P> struct ChildRule {
    std::string_view name;
    ChildAccess<P> access{};
    bool mayRepeat = false;
    bool isMissed = false; // it changes how the document looks, and we do not show that: it is reported
};

// Whether the value of the element says that there is nothing, such as w:val="none".
bool isOff(const XmlElement& element);

// Internal to the .docx importer: an element with properties, one of its children, and so on. A reader takes
// out what it understands. What nobody took is kept in `unknown` (SPEC 8.4):
//
// - An attribute stays if nobody took it, also one with a value that we do not know, or for which only the
//   nearest one is in the model. Its path is that from the owner's element, with `w` as the prefix and
//   counted from 1 where names may repeat, with how many there are: w:pBdr/w:top, w:tabs/w:tab[2 of 3].
// - A child stays as it is. One that is deeper is in its parents, with nothing else in them:
//   <w:pBdr><w:bar .../></w:pBdr>.
// - An mc:AlternateContent whose Fallback has children that we know is read from there. It stays as a whole,
// in
//   the first child that it stands for: <w:numFmt><mc:AlternateContent>...</mc:AlternateContent></w:numFmt>.
class PropElement {
public:
    PropElement(const XmlElement& element, PartReading& part, UnknownProps& unknown, std::string path = {});

    const XmlElement& element() const { return element_; }
    PartReading& part() const { return *part_; }

    // The value of an attribute, if there is one. The first one, if two prefixes give two the same name.
    std::optional<std::string_view> peek(std::string_view name, std::string_view uri = wordUri) const;
    std::optional<std::string_view> take(std::string_view name, std::string_view uri = wordUri);
    std::optional<bool> takeFlag(std::string_view name); // a switch such as w:default="1"
    std::optional<bool> takeOnOff();                     // the element is a switch: w:val, on without one
    std::optional<std::u16string> takeText(std::string_view name);
    // A whole number or a length, brought into the range and reported if it is not there. `unit` is that of a
    // number without one; "12pt" says it itself.
    std::optional<std::int64_t> takeNumber(std::string_view name, std::int64_t least, std::int64_t most);
    std::optional<Emu> takeLength(std::string_view name, Emu unit, Emu least, Emu most);
    std::optional<TableWidth> takeWidth(); // w:w with w:type
    std::optional<Color> takeColor(std::string_view name);
    // If the name is not listed, the nearest value. Then the attribute stays, so a writer can write it again
    // as long as the model has that value.
    template <class T> std::optional<T> takeName(std::string_view name, const ValueNames<T>& names) {
        const auto text = peek(name);
        const auto value = text ? names.find(*text) : std::nullopt;
        if (value)
            take(name);
        if (value || !text || !names.nearest)
            return value;
        reportNearest(name);
        return names.nearest;
    }
    void reportNearest(std::string_view name);
    // Keeps the attribute `name` too, although it was read, if one of the others is there: in Word that one
    // wins as long as both are, so a writer must know whether the value is still the one it was read with.
    void keepBeside(std::string_view name, std::initializer_list<std::string_view> others);
    // The same for a color, with the attributes of the theme that go with it: `kind` is Color or Fill.
    void keepBesideTheme(std::string_view name, std::string_view kind = "Color");

    // Reads the children by their rules. The caller reads `others` itself.
    template <class P>
    void children(std::span<const ChildRule<P>> rules, P& props,
                  std::initializer_list<std::string_view> others = {});

    void leaveChildren() { areChildrenRead_ = true; } // somebody else reads them
    void keep();                                      // the whole element, as if no rule knew it
    const XmlElement& handOver();                     // to a reader that takes care of all in it
    void finish();                                    // keeps what is left. Once, at the end

private:
    struct Attribute {
        XmlAttribute xml;
        bool isTaken = false;
    };

    void keepChild(const XmlElement& child);
    void addKept(const XmlElement& element, std::string_view path);
    std::string pathOf(std::string_view child, std::size_t position,
                       std::size_t count = 0) const; // 0: it does not repeat

    XmlElement element_;
    PartReading* part_;
    UnknownProps* unknown_;
    std::string path_;
    std::vector<Attribute> attributes_;
    bool areChildrenRead_ = false;
    bool isDone_ = false;
};

template <class P>
void PropElement::children(std::span<const ChildRule<P>> rules, P& props,
                           std::initializer_list<std::string_view> others) {
    constexpr std::size_t mostRules = 64;
    assert(rules.size() <= mostRules);
    areChildrenRead_ = true;
    std::array<std::size_t, mostRules> seen{};
    std::array<std::size_t, mostRules> counts{}; // of names that may repeat
    const auto ruleOf = [&](const XmlElement& child) {
        const std::string_view name =
            child.namespaceUri() == wordUri ? child.localName() : std::string_view{};
        return std::ranges::find(rules, name, &ChildRule<P>::name);
    };
    const auto isOther = [&](const XmlElement& child) { // then it has a rule too
        return child.namespaceUri() == wordUri &&
               std::ranges::find(others, child.localName()) != others.end();
    };
    const auto read = [&](const XmlElement& child, UnknownProps& unknown) {
        const auto rule = ruleOf(child);
        const std::size_t position = ++seen[static_cast<std::size_t>(rule - rules.begin())];
        if (position > 1 && !rule->mayRepeat) {
            part_->document.add(LossSeverity::Approximated, LossCode::Repeated, child.name());
            return;
        }
        if (isOther(child))
            return;
        PropElement inner(child, *part_, unknown,
                          pathOf(rule->name, rule->mayRepeat ? position : 0,
                                 counts[static_cast<std::size_t>(rule - rules.begin())]));
        rule->access.read(inner, props);
        inner.finish();
    };
    const auto isRead = [&](const XmlElement& child) {
        const auto rule = ruleOf(child);
        return rule != rules.end() && rule->access.read != nullptr;
    };
    if (std::ranges::any_of(rules, &ChildRule<P>::mayRepeat))
        for (XmlElement child = element_.firstChild(); child; child = child.next())
            if (const auto rule = ruleOf(child); rule != rules.end())
                ++counts[static_cast<std::size_t>(rule - rules.begin())];
    for (XmlElement child = element_.firstChild(); child; child = child.next()) {
        if (isRead(child) || isOther(child)) {
            read(child, *unknown_);
            continue;
        }
        std::vector<XmlElement> older = alternativeOf(child);
        std::erase_if(older, [&](const XmlElement& each) { return !isRead(each); });
        if (older.empty()) {
            const auto rule = ruleOf(child);
            if (rule != rules.end() && rule->isMissed && !isOff(child))
                part_->document.add(LossSeverity::Preserved, LossCode::NotShown, child.name());
            keepChild(child);
            continue;
        }
        // All of it stays, inside the first child that it stands for.
        addKept(child, pathOf(older.front().localName(), 0));
        UnknownProps isKept;
        for (const XmlElement& each : older)
            read(each, isKept);
        part_->document.add(LossSeverity::Approximated, LossCode::UnsupportedValue,
                            std::string(older.front().name()) + " " + std::string(child.name()));
    }
}

} // namespace de
