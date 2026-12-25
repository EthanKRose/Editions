#include "io/docx/drawing_reader.h"

#include "core/commands/table_grid.h"
#include "io/docx/prop_element.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace de {

namespace {

constexpr std::string_view placeUri =
    "http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing";
constexpr std::string_view pictureUri = "http://schemas.openxmlformats.org/drawingml/2006/picture";

constexpr std::array originList{ValueName<FloatOrigin>{"page", FloatOrigin::Page},
                                ValueName<FloatOrigin>{"margin", FloatOrigin::Margin},
                                ValueName<FloatOrigin>{"column", FloatOrigin::Column},
                                ValueName<FloatOrigin>{"paragraph", FloatOrigin::Paragraph},
                                ValueName<FloatOrigin>{"line", FloatOrigin::Line},
                                ValueName<FloatOrigin>{"character", FloatOrigin::Character}};
constexpr ValueNames<FloatOrigin> originNames{originList, FloatOrigin::Margin};

constexpr std::array sideList{
    ValueName<WrapSide>{"bothSides", WrapSide::Both}, ValueName<WrapSide>{"left", WrapSide::Left},
    ValueName<WrapSide>{"right", WrapSide::Right}, ValueName<WrapSide>{"largest", WrapSide::Largest}};
constexpr ValueNames<WrapSide> sideNames{sideList, WrapSide::Both};

constexpr std::array alignList{ValueName<FloatAlignment>{"left", FloatAlignment::Start},
                               ValueName<FloatAlignment>{"top", FloatAlignment::Start},
                               ValueName<FloatAlignment>{"center", FloatAlignment::Center},
                               ValueName<FloatAlignment>{"right", FloatAlignment::End},
                               ValueName<FloatAlignment>{"bottom", FloatAlignment::End},
                               ValueName<FloatAlignment>{"inside", FloatAlignment::Inside},
                               ValueName<FloatAlignment>{"outside", FloatAlignment::Outside}};
constexpr ValueNames<FloatAlignment> alignNames{alignList, FloatAlignment::Start};

// Reads values and reports those that the model has only roughly. They all stay in the kept XML.
class DrawingReader {
public:
    explicit DrawingReader(PartReading& part) : part_(part) {}

    std::int64_t number(const XmlElement& element, std::string_view name, std::int64_t least,
                        std::int64_t most, std::int64_t fallback) {
        const auto text = element ? element.attribute("", name) : std::nullopt;
        return text ? inRange(*text, std::string(element.name()) + " " + std::string(name), least, most,
                              fallback)
                    : fallback;
    }

    bool flag(const XmlElement& element, std::string_view name, bool fallback) {
        const auto text = element.attribute("", name);
        return text ? flagOf(*text).value_or(fallback) : fallback;
    }

    // Such as a:srcRect l="25000": a quarter, which can also be said as "25%".
    std::int32_t cut(const XmlElement& crop, std::string_view edge) {
        constexpr std::int64_t most = 1'000'000; // ten times the picture
        const std::string text = crop ? std::string(crop.attribute("", edge).value_or("0")) : "0";
        const bool isPercent = text.ends_with('%');
        const auto value = numberOf(std::string_view(text).substr(0, text.size() - (isPercent ? 1 : 0)),
                                    -most, most, isPercent ? 1000 : 1);
        return value ? static_cast<std::int32_t>(value->value) : 0;
    }

    FloatPosition position(const XmlElement& element, FloatPosition fallback) {
        if (!element)
            return fallback;
        FloatPosition result;
        result.origin = name(element, "relativeFrom", originNames, fallback.origin);
        if (const XmlElement align = element.child(placeUri, "align"))
            result.alignment = named(align.text(), std::string(align.name()), alignNames);
        else if (const XmlElement offset = element.child(placeUri, "posOffset"))
            result.offset =
                inRange(offset.text(), std::string(offset.name()), -maxSaneWidth, maxSaneWidth, 0);
        return result;
    }

    FloatLayout layout(const XmlElement& anchor) {
        FloatLayout result;
        for (XmlElement child = anchor.firstChild(); child; child = child.next()) {
            if (child.namespaceUri() != placeUri || !child.localName().starts_with("wrap"))
                continue;
            const std::string_view wrap = child.localName();
            const bool isBehind = flag(anchor, "behindDoc", false);
            result.wrap = wrap == "wrapNone"           ? (isBehind ? WrapMode::Behind : WrapMode::InFront)
                          : wrap == "wrapTight"        ? WrapMode::Tight
                          : wrap == "wrapThrough"      ? WrapMode::Through
                          : wrap == "wrapTopAndBottom" ? WrapMode::TopAndBottom
                                                       : WrapMode::Square;
            result.side = name(child, "wrapText", sideNames, WrapSide::Both);
        }
        if (const XmlElement simple = anchor.child(placeUri, "simplePos");
            simple && flag(anchor, "simplePos", false)) {
            result.horizontal = {FloatOrigin::Page, number(simple, "x", -maxSaneWidth, maxSaneWidth, 0), {}};
            result.vertical = {FloatOrigin::Page, number(simple, "y", -maxSaneWidth, maxSaneWidth, 0), {}};
        } else {
            result.horizontal = position(placed(anchor, "positionH"), result.horizontal);
            result.vertical = position(placed(anchor, "positionV"), result.vertical);
        }
        result.distanceTop = number(anchor, "distT", 0, maxSaneWidth, 0);
        result.distanceBottom = number(anchor, "distB", 0, maxSaneWidth, 0);
        result.distanceLeft = number(anchor, "distL", 0, maxSaneWidth, 0);
        result.distanceRight = number(anchor, "distR", 0, maxSaneWidth, 0);
        result.stackOrder = static_cast<std::uint32_t>(number(anchor, "relativeHeight", 0, UINT32_MAX, 0));
        result.allowOverlap = flag(anchor, "allowOverlap", true);
        result.layoutInCell = flag(anchor, "layoutInCell", true);
        result.lockAnchor = flag(anchor, "locked", false);
        return result;
    }

    // The bytes behind a:blip. None if they are not in the file.
    Blob bytes(const XmlElement& blip) {
        DocxReading& document = part_.document;
        const auto embedded = blip.attribute(relationshipUri, "embed");
        const std::string_view id = embedded.value_or(blip.attribute(relationshipUri, "link").value_or(""));
        const Relationship* const relationship = part_.find(id);
        if (relationship != nullptr && relationship->external) {
            document.add(LossSeverity::Preserved, LossCode::LinkedPicture, relationship->target);
            return {};
        }
        const Part* const media = relationship != nullptr ? part_.target(*relationship) : nullptr;
        if (media == nullptr) {
            document.add(LossSeverity::Lost, LossCode::MissingTarget,
                         std::string(blip.name()) + " " + std::string(id));
            return {};
        }
        const auto [known, isNew] = document.media.try_emplace(media->entry.name);
        if (!isNew)
            return known->second;
        auto unpacked = OpcPackage::bytesOf(*media, document.cancel);
        document.checkStop();
        if (unpacked)
            known->second = Blob(std::move(unpacked).value());
        else
            document.addDamaged(media->entry.name);
        return known->second;
    }

private:
    // The child of this name, which can be there for older programs only.
    XmlElement placed(const XmlElement& anchor, std::string_view name) {
        if (const XmlElement found = anchor.child(placeUri, name))
            return found;
        for (XmlElement child = anchor.firstChild(); child; child = child.next())
            for (const XmlElement& each : alternativeOf(child))
                if (each.is(placeUri, name)) {
                    part_.document.add(LossSeverity::Approximated, LossCode::UnsupportedValue,
                                       std::string(each.name()) + " " + std::string(child.name()));
                    return each;
                }
        return {};
    }

    std::int64_t inRange(std::string_view text, const std::string& where, std::int64_t least,
                         std::int64_t most, std::int64_t fallback) {
        const auto value = numberOf(text, least, most);
        if (value && !value->isInRange)
            part_.document.add(LossSeverity::Approximated, LossCode::OutOfRange, where);
        return value ? value->value : fallback;
    }

    template <class T> T named(std::string_view text, const std::string& where, const ValueNames<T>& names) {
        if (const auto value = names.find(text))
            return *value;
        part_.document.add(LossSeverity::Approximated, LossCode::UnsupportedValue,
                           where + "=" + std::string(text));
        return names.nearest.value_or(T{});
    }

    template <class T>
    T name(const XmlElement& element, std::string_view attribute, const ValueNames<T>& names, T fallback) {
        const auto text = element.attribute("", attribute);
        return text ? named(*text, std::string(element.name()) + " " + std::string(attribute), names)
                    : fallback;
    }

    PartReading& part_;
};

// The child of this name, if there is an element at all.
XmlElement inside(const XmlElement& element, std::string_view uri, std::string_view name) {
    return element ? element.child(uri, name) : XmlElement();
}

} // namespace

Ref<Image> readPicture(const XmlElement& drawing, PartReading& part) {
    const XmlElement place = drawing.firstChild();
    if (!place || place.next() || !(place.is(placeUri, "inline") || place.is(placeUri, "anchor")))
        return nullptr;
    const XmlElement data = inside(inside(place, drawingUri, "graphic"), drawingUri, "graphicData");
    const XmlElement picture = inside(data, pictureUri, "pic");
    const XmlElement fill = inside(picture, pictureUri, "blipFill");
    const XmlElement blip = inside(fill, drawingUri, "blip");
    if (!blip || data.firstChild().next())
        return nullptr;

    DrawingReader reader(part);
    Image image;
    const XmlElement extent = place.child(placeUri, "extent");
    image.width = reader.number(extent, "cx", 1, maxSaneWidth, 1);
    image.height = reader.number(extent, "cy", 1, maxSaneWidth, 1);
    if (place.localName() == "anchor")
        image.layout = reader.layout(place);
    if (const XmlElement about = place.child(placeUri, "docPr"))
        image.altText = legalUtf16(about.attribute("", "descr").value_or(""));
    const XmlElement shape = inside(inside(picture, pictureUri, "spPr"), drawingUri, "xfrm");
    if (shape && (reader.number(shape, "rot", INT32_MIN, INT32_MAX, 0) != 0 ||
                  reader.flag(shape, "flipH", false) || reader.flag(shape, "flipV", false)))
        part.document.add(LossSeverity::Preserved, LossCode::NotShown, shape.name());
    const XmlElement crop = fill.child(drawingUri, "srcRect");
    image.crop = {reader.cut(crop, "l"), reader.cut(crop, "t"), reader.cut(crop, "r"), reader.cut(crop, "b")};
    image.blob = reader.bytes(blip);
    image.original = std::make_shared<const OpaqueXml>(opaqueOf(drawing, part));
    return std::make_shared<const Image>(std::move(image));
}

} // namespace de
