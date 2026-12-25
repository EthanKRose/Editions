#pragma once

#include "core/base/units.h"
#include "io/base/loss_report.h"
#include "io/docx/prop_element.h"
#include "io/docx/xml_writer.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace de {

// Where a table of rules puts a child of this name. Without a name: a child from another namespace.
struct ChildPlace {
    std::size_t rank = 0;
    bool isRead = false; // the reader makes something of the model from it
    bool mayRepeat = false;
};

template <auto Rules> ChildPlace placeIn(std::string_view name) {
    const auto rules = Rules();
    for (std::size_t i = 0; i < rules.size(); ++i)
        if (rules[i].name == name)
            return {2 * i, rules[i].access.read != nullptr, rules[i].mayRepeat};
    const bool hasChange = !rules.empty() && rules.back().name.ends_with("Change"); // which is the last one
    return {2 * (rules.size() - (hasChange ? 1 : 0)) - 1, false, true};
}

// Gives the XML of kept content for the part that is written: its relationship IDs are other ones there.
using KeptXml = std::function<std::string(const OpaqueXml&)>;

class PropWriting; // prop_writing.h

// Internal to the .docx exporter: an element of WordprocessingML with properties before it is written. The
// functions `write` of the rules fill it, and what was kept beside the properties is then added. An element
// in which nothing was put is left out. Names are without their prefix.
class PropDraft {
public:
    using PlaceOf = ChildPlace (*)(std::string_view name);

    // The other one must outlive the draft.
    PropDraft(PropWriting& writing, std::string_view name, PlaceOf placeOf = nullptr)
        : writing_(&writing), name_(name), placeOf_(placeOf) {}

    PropWriting& writing() const { return *writing_; }

    void set() { isThere_ = true; } // written also with nothing in it
    void attribute(std::string_view name, std::string_view value);
    void attribute(std::string_view name, std::int64_t value) { attribute(name, std::to_string(value)); }
    // At its place among the children, behind those of the same name. Valid until the next one is added.
    PropDraft& add(std::string_view name, PlaceOf placeOf = nullptr);

    // Adds what the rules make of the properties.
    template <class P> void children(std::span<const ChildRule<P>> rules, const P& props) {
        for (const ChildRule<P>& rule : rules)
            if (rule.access.write != nullptr)
                rule.access.write(props, *this, rule.name);
    }
    // Adds an element such as w:rPr with all of the properties. In prop_writing.h.
    template <class P, auto Rules> void addProps(std::string_view name, const P& props);
    // Adds what was kept, as far as it still says what the model has: a reader must make the same of the
    // element with it as without it, which `isSame` tells. What belongs to a value that was changed goes.
    // Reported is only what has no place any more.
    void addKept(const UnknownProps& kept, const std::function<bool(const PropDraft&)>& isSame);

    bool isEmpty() const;
    void write(XmlWriter& out, const KeptXml& keptXml) const; // nothing if it is empty
    void writeAttributes(XmlWriter& out) const;
    void writeChildren(XmlWriter& out, const KeptXml& keptXml) const;

private:
    struct Attribute {
        std::string name; // as it was kept, or with w:
        std::string uri, value;
    };
    struct Choice; // kept content with a say in what the element means
    struct Step {
        std::string_view name;
        std::size_t position = 0, count = 0; // 0: does not repeat
    };

    PropDraft(PropWriting& writing, std::shared_ptr<const OpaqueXml> kept, std::size_t rank)
        : writing_(&writing), kept_(std::move(kept)), rank_(rank) {}

    static std::vector<Step> stepsOf(std::string_view path);
    PropDraft& insert(PropDraft child);
    PropDraft* find(std::string_view name, std::size_t position = 1);
    std::size_t countOf(std::string_view name) const;
    void place(const XmlElement& element, const OpaqueXml& source, const std::string& path,
               std::vector<Choice>& choices);
    bool apply(const Choice& choice); // whether it can still be right
    void setAttribute(const UnknownAttribute& kept);

    PropWriting* writing_;
    std::string name_;
    PlaceOf placeOf_ = nullptr;
    bool isThere_ = false;
    std::vector<Attribute> attributes_;
    std::vector<PropDraft> children_;       // in the order of the schema
    std::shared_ptr<const OpaqueXml> kept_; // instead of all that
    std::size_t rank_ = 0;
};

// Writes an attribute that was kept, with a declaration of its namespace if that is missing here.
void writeKeptAttribute(XmlWriter& out, std::string_view name, std::string_view uri, std::string_view value);

// A length as a whole number of units, the nearest one.
constexpr std::int64_t inUnits(Emu length, Emu unit) {
    return (length + (length < 0 ? -unit : unit) / 2) / unit;
}

} // namespace de
