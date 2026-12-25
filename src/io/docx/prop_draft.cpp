#include "io/docx/prop_draft.h"

#include "io/base/unicode.h"
#include "io/docx/prop_writing.h"
#include "io/docx/unknown_content.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <memory>
#include <optional>

namespace de {

namespace {

std::string_view localOf(std::string_view name) {
    const std::size_t colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

// Attributes of an element that say one thing together: the first ones beat the last one in Word. Only as a
// whole do they stay or go.
struct Group {
    std::string_view element; // empty: any
    std::array<std::string_view, 4> names;
};
constexpr std::array groups{Group{"ind", {"leftChars", "startChars", "left", "start"}},
                            Group{"ind", {"rightChars", "endChars", "right", "end"}},
                            Group{"ind", {"hangingChars", "firstLineChars", "hanging", "firstLine"}},
                            Group{"spacing", {"beforeLines", "before", "", ""}},
                            Group{"spacing", {"afterLines", "after", "", ""}},
                            Group{"spacing", {"line", "lineRule", "", ""}},
                            Group{"color", {"themeColor", "themeTint", "themeShade", "val"}},
                            Group{"", {"themeColor", "themeTint", "themeShade", "color"}},
                            Group{"", {"themeFill", "themeFillTint", "themeFillShade", "fill"}},
                            Group{"", {"w", "type", "", ""}}};

// The name of the group, which is that of its first attribute or of the only one.
std::string_view groupOf(std::string_view element, std::string_view attribute) {
    for (const Group& group : groups)
        if ((group.element.empty() || group.element == element) &&
            std::ranges::find(group.names, attribute) != group.names.end())
            return group.names.front();
    return attribute;
}

// Whether the element says nothing without w:val, which it must have.
bool needsValue(std::string_view name) {
    static constexpr std::array<std::string_view, 12> names{"shd",     "u",       "top",     "left",
                                                            "start",   "bottom",  "right",   "end",
                                                            "between", "insideH", "insideV", "color"};
    return std::ranges::find(names, name) != names.end();
}

} // namespace

struct PropDraft::Choice {
    std::string path; // of the element that has it
    std::string group = {};
    std::vector<const UnknownAttribute*> attributes = {};
    // Or an mc:AlternateContent, which takes the place of these children.
    std::shared_ptr<const OpaqueXml> alternative = {};
    std::vector<std::string> replaced = {};
};

std::vector<PropDraft::Step> PropDraft::stepsOf(std::string_view path) {
    std::vector<Step> steps;
    while (!path.empty()) {
        const std::size_t end = std::min(path.find('/'), path.size());
        const std::string_view text = path.substr(0, end);
        const std::size_t bracket = std::min(text.find('['), text.size());
        Step step{localOf(text.substr(0, bracket))};
        if (bracket != text.size()) { // [2 of 3]
            const char* const last = text.data() + text.size();
            const auto position = std::from_chars(text.data() + bracket + 1, last, step.position);
            if (last - position.ptr > 4)
                std::from_chars(position.ptr + 4, last, step.count);
        }
        steps.push_back(step);
        path.remove_prefix(std::min(end + 1, path.size()));
    }
    return steps;
}

void PropDraft::attribute(std::string_view name, std::string_view value) {
    attributes_.push_back({"w:" + std::string(name), std::string(wordUri), std::string(value)});
}

PropDraft& PropDraft::insert(PropDraft child) {
    const auto behind = std::ranges::upper_bound(children_, child.rank_, {},
                                                 [](const PropDraft& each) { return each.rank_; });
    return *children_.insert(behind, std::move(child));
}

PropDraft& PropDraft::add(std::string_view name, PlaceOf placeOf) {
    PropDraft child(*writing_, name, placeOf);
    child.rank_ = placeOf_ != nullptr ? placeOf_(name).rank : 0;
    return insert(std::move(child));
}

PropDraft* PropDraft::find(std::string_view name, std::size_t position) {
    for (PropDraft& child : children_)
        if (!child.kept_ && child.name_ == name && --position == 0)
            return &child;
    return nullptr;
}

std::size_t PropDraft::countOf(std::string_view name) const {
    return static_cast<std::size_t>(std::ranges::count_if(
        children_, [&](const PropDraft& child) { return !child.kept_ && child.name_ == name; }));
}

bool PropDraft::isEmpty() const {
    return !kept_ && !isThere_ && attributes_.empty() && std::ranges::all_of(children_, &PropDraft::isEmpty);
}

// Puts kept content where it was. An element without attributes that a reader understands stands for the path
// to what is in it.
void PropDraft::place(const XmlElement& element, const OpaqueXml& source, const std::string& path,
                      std::vector<Choice>& choices) {
    const auto keptOf = [&](const XmlElement& each) {
        OpaqueXml kept{each.xml(), each.namespaces(), source.relationships, {}, {}};
        return std::make_shared<const OpaqueXml>(std::move(kept));
    };
    const bool isOurs = element.namespaceUri() == wordUri;
    const std::string name(element.localName());
    const ChildPlace here = placeOf_ != nullptr ? placeOf_(isOurs ? name : "") : ChildPlace{};
    const bool isPath = here.isRead && element.attributes().empty() && element.firstChild();
    if (isPath && (name == "tab" || name == "col" || name == "gridCol")) { // which one, nothing says
        writing_->report().add(
            LossSeverity::Lost, LossCode::UnknownElement,
            toUtf16(std::string(element.name()) + " " + std::string(element.firstChild().name())));
        return;
    }
    if (!isPath || here.mayRepeat) {
        insert({*writing_, keptOf(element), here.rank});
        return;
    }
    for (XmlElement child = element.firstChild(); child; child = child.next()) {
        std::vector<std::string> replaced;
        for (const XmlElement& older : alternativeOf(child))
            if (older.namespaceUri() == wordUri && placeOf_(older.localName()).isRead)
                replaced.emplace_back(older.localName());
        if (!replaced.empty())
            choices.push_back({path, {}, {}, keptOf(child), std::move(replaced)});
        else if (PropDraft* const inner = find(name)) // otherwise that value was taken away
            inner->place(child, source, std::string(path).append(path.empty() ? "w:" : "/w:").append(name),
                         choices);
    }
}

void PropDraft::setAttribute(const UnknownAttribute& kept) {
    const std::string name =
        kept.namespaceUri == wordUri ? "w:" + std::string(localOf(kept.name)) : kept.name;
    const auto same = std::ranges::find_if(attributes_, [&](const Attribute& each) {
        return each.uri == kept.namespaceUri && localOf(each.name) == localOf(name);
    });
    if (same != attributes_.end())
        same->value = kept.value;
    else
        attributes_.push_back({name, kept.namespaceUri, kept.value});
}

bool PropDraft::apply(const Choice& choice) {
    PropDraft* at = this;
    bool isNew = false;
    for (const Step& step : stepsOf(choice.path)) {
        PropDraft* next = at->find(step.name, std::max<std::size_t>(step.position, 1));
        if (step.position != 0 && (next == nullptr || at->countOf(step.name) != step.count))
            return false;
        isNew = next == nullptr;
        at = isNew ? &at->add(step.name) : next;
    }
    if (choice.alternative) {
        std::erase_if(at->children_, [&](const PropDraft& child) {
            return !child.kept_ && std::ranges::find(choice.replaced, child.name_) != choice.replaced.end();
        });
        at->insert({*writing_, choice.alternative, at->placeOf_(choice.replaced.front()).rank});
        return true;
    }
    // What the model says and the kept attributes do not would be beaten by them.
    for (const Attribute& each : at->attributes_)
        if (each.uri == wordUri && groupOf(at->name_, localOf(each.name)) == choice.group &&
            std::ranges::none_of(choice.attributes, [&](const UnknownAttribute* kept) {
                return localOf(kept->name) == localOf(each.name);
            }))
            return false;
    if (at == this && std::ranges::any_of(attributes_, [&](const Attribute& each) {
            return each.uri == wordUri && localOf(each.name) == choice.group;
        }))
        return false; // the caller wrote it, and no rule reads it
    for (const UnknownAttribute* each : choice.attributes)
        at->setAttribute(*each);
    return !isNew || !needsValue(at->name_) ||
           std::ranges::any_of(at->attributes_, [](const Attribute& each) { return each.name == "w:val"; });
}

void PropDraft::addKept(const UnknownProps& kept, const std::function<bool(const PropDraft&)>& isSame) {
    std::vector<Choice> choices;
    for (const OpaqueXml& element : kept.elements)
        if (const auto xml = XmlDocument::parseFragment(element.xml, element.namespaces, Limits()))
            place(xml.value().root(), element, {}, choices);
        else
            writing_->report().add(LossSeverity::Lost, LossCode::UnknownElement, toUtf16(element.xml));
    for (const UnknownAttribute& each : kept.attributes) {
        if (writing_->isNew() && each.namespaceUri == wordUri && each.name.find("heme") != std::string::npos)
            continue; // pasted from a document with a theme, which this one does not have
        const std::vector<Step> steps = stepsOf(each.element);
        const std::string_view element = steps.empty() ? std::string_view(name_) : steps.back().name;
        const std::string group(each.namespaceUri == wordUri ? groupOf(element, localOf(each.name))
                                                             : std::string_view());
        const auto known = std::ranges::find_if(choices, [&](const Choice& choice) {
            return !choice.alternative && choice.path == each.element && choice.group == group;
        });
        if (known == choices.end())
            choices.push_back({each.element, group, {&each}});
        else
            known->attributes.push_back(&each);
    }
    const auto reportCounted = [&](const Choice& choice) {
        if (choice.path.ends_with(']'))
            for (const UnknownAttribute* each : choice.attributes)
                writing_->report().add(LossSeverity::Lost, LossCode::UnknownElement,
                                       toUtf16(choice.path + " " + each->name));
    };
    std::vector<const Choice*> doubtful;
    for (const Choice& choice : choices) {
        PropDraft next = *this;
        if (!next.apply(choice))
            reportCounted(choice);
        else if (choice.path.empty() && !choice.alternative)
            *this = std::move(next); // no rule reads those of the element itself
        else
            doubtful.push_back(&choice);
    }
    if (doubtful.empty())
        return;
    PropDraft all = *this;
    if (std::ranges::all_of(doubtful, [&](const Choice* choice) { return all.apply(*choice); }) &&
        isSame(all)) {
        *this = std::move(all);
        return;
    }
    for (const Choice* choice : doubtful) {
        PropDraft next = *this;
        if (next.apply(*choice) && isSame(next))
            *this = std::move(next);
        else
            reportCounted(*choice);
    }
}

void PropDraft::write(XmlWriter& out, const KeptXml& keptXml) const {
    if (isEmpty())
        return;
    if (kept_) {
        out.raw(keptXml(*kept_), kept_->namespaces);
        return;
    }
    out.start("w:" + name_);
    writeAttributes(out);
    writeChildren(out, keptXml);
    out.end();
}

void PropDraft::writeAttributes(XmlWriter& out) const {
    for (const Attribute& each : attributes_)
        writeKeptAttribute(out, each.name, each.uri, each.value);
}

void PropDraft::writeChildren(XmlWriter& out, const KeptXml& keptXml) const {
    for (const PropDraft& child : children_)
        child.write(out, keptXml);
}

void writeKeptAttribute(XmlWriter& out, std::string_view name, std::string_view uri, std::string_view value) {
    const std::size_t colon = name.find(':');
    std::string prefix(colon == std::string_view::npos ? "" : name.substr(0, colon));
    if (uri.empty() || prefix.empty() || prefix == "xml") {
        out.attribute(name, value);
        return;
    }
    if (!out.isDeclared(prefix, uri)) {
        const std::string first = prefix;
        for (int number = 1; out.isInForce(prefix) && !out.isDeclared(prefix, uri); ++number)
            prefix = first + std::to_string(number);
        if (!out.isDeclared(prefix, uri))
            out.attribute("xmlns:" + prefix, uri);
    }
    out.attribute(prefix + ":" + std::string(localOf(name)), value);
}

} // namespace de
