#include "io/base/unicode.h"
#include "io/docx/drawing_reader.h"
#include "io/docx/property_writers.h"
#include "io/docx/story_writer.h"
#include "io/docx/unknown_content.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>

namespace de {

namespace {

// Writes a drawing with DrawingML, whose attributes are in no namespace.
class DrawingWriter {
public:
    explicit DrawingWriter(PartWriting& part) : part_(part), out_(part.out) {}

    // w:drawing with what the model has. `graphic` is the kept picture, or none.
    void write(const Image& image, const XmlElement& graphic, const std::string& media) {
        out_.start("w:drawing");
        const std::string id = part_.document.newDrawingId();
        if (image.layout)
            startAnchor(image, *image.layout);
        else
            open("wp:inline", {{"distT", "0"}, {"distB", "0"}, {"distL", "0"}, {"distR", "0"}});
        if (!image.layout)
            element("wp:extent", {{"cx", size(image.width)}, {"cy", size(image.height)}});
        element("wp:docPr", {{"id", id}, {"name", "Picture " + id}, {"descr", toUtf8(image.altText)}});
        if (graphic)
            out_.raw(graphic.xml(), graphic.namespaces());
        else
            writeGraphic(image, id, media);
        out_.end();
        out_.end();
    }

private:
    using Attributes = std::initializer_list<std::pair<std::string_view, std::string>>;

    static std::string size(Emu length) { return std::to_string(std::max<Emu>(length, 1)); }

    void open(std::string_view name, Attributes attributes) {
        out_.start(name);
        for (const auto& [attribute, value] : attributes)
            out_.attribute(attribute, std::string_view(value));
    }
    void element(std::string_view name, Attributes attributes) {
        open(name, attributes);
        out_.end();
    }

    // Up to and with the wrapping, in the order of CT_Anchor.
    void startAnchor(const Image& image, const FloatLayout& layout) {
        const auto flag = [](bool isSet) { return std::string(isSet ? "1" : "0"); };
        open("wp:anchor", {{"distT", std::to_string(layout.distanceTop)},
                           {"distB", std::to_string(layout.distanceBottom)},
                           {"distL", std::to_string(layout.distanceLeft)},
                           {"distR", std::to_string(layout.distanceRight)},
                           {"simplePos", "0"},
                           {"relativeHeight", std::to_string(layout.stackOrder)},
                           {"behindDoc", flag(layout.wrap == WrapMode::Behind)},
                           {"locked", flag(layout.lockAnchor)},
                           {"layoutInCell", flag(layout.layoutInCell)},
                           {"allowOverlap", flag(layout.allowOverlap)}});
        element("wp:simplePos", {{"x", "0"}, {"y", "0"}});
        writePosition("wp:positionH", layout.horizontal, true);
        writePosition("wp:positionV", layout.vertical, false);
        element("wp:extent", {{"cx", size(image.width)}, {"cy", size(image.height)}});
        const std::string side(nameOf(layout.side, sideNames));
        switch (layout.wrap) {
        case WrapMode::Square:
            element("wp:wrapSquare", {{"wrapText", side}});
            break;
        case WrapMode::Tight:
        case WrapMode::Through: // around the whole picture, in 21,600ths of its size
            open(layout.wrap == WrapMode::Tight ? "wp:wrapTight" : "wp:wrapThrough", {{"wrapText", side}});
            open("wp:wrapPolygon", {});
            element("wp:start", {{"x", "0"}, {"y", "0"}});
            for (const auto& [x, y] : {std::pair("0", "21600"), std::pair("21600", "21600"),
                                       std::pair("21600", "0"), std::pair("0", "0")})
                element("wp:lineTo", {{"x", x}, {"y", y}});
            out_.end();
            out_.end();
            break;
        case WrapMode::TopAndBottom:
            element("wp:wrapTopAndBottom", {});
            break;
        case WrapMode::InFront:
        case WrapMode::Behind:
            element("wp:wrapNone", {});
            break;
        }
    }

    // ST_RelFromH has no paragraph and line, and ST_RelFromV no column and character.
    void writePosition(std::string_view name, const FloatPosition& position, bool isAcross) {
        FloatOrigin origin = position.origin;
        if (isAcross && (origin == FloatOrigin::Paragraph || origin == FloatOrigin::Line))
            origin = FloatOrigin::Column;
        if (!isAcross && (origin == FloatOrigin::Column || origin == FloatOrigin::Character))
            origin = FloatOrigin::Paragraph;
        open(name, {{"relativeFrom", std::string(nameOf(origin, originNames))}});
        if (position.alignment) {
            const std::array<std::string_view, 5> across{"left", "center", "right", "inside", "outside"};
            const std::array<std::string_view, 5> down{"top", "center", "bottom", "inside", "outside"};
            out_.start("wp:align");
            out_.text((isAcross ? across : down).at(static_cast<std::size_t>(*position.alignment)));
        } else {
            out_.start("wp:posOffset");
            out_.text(std::to_string(position.offset));
        }
        out_.end();
        out_.end();
    }

    void writeGraphic(const Image& image, const std::string& id, const std::string& media) {
        open("a:graphic", {{"xmlns:a", std::string(drawingUri)}});
        open("a:graphicData", {{"uri", std::string(pictureUri)}});
        open("pic:pic", {{"xmlns:pic", std::string(pictureUri)}});
        open("pic:nvPicPr", {});
        element("pic:cNvPr", {{"id", id}, {"name", "Picture " + id}});
        element("pic:cNvPicPr", {});
        out_.end();
        open("pic:blipFill", {});
        open("a:blip", {});
        if (!media.empty())
            out_.attribute("r:embed",
                           part_.relationshipTo(std::string(relationshipUri) + "/image", media, false));
        out_.end();
        if (image.crop != Crop())
            element("a:srcRect", {{"l", std::to_string(image.crop.left)},
                                  {"t", std::to_string(image.crop.top)},
                                  {"r", std::to_string(image.crop.right)},
                                  {"b", std::to_string(image.crop.bottom)}});
        open("a:stretch", {});
        element("a:fillRect", {});
        out_.end();
        out_.end();
        open("pic:spPr", {});
        open("a:xfrm", {});
        element("a:off", {{"x", "0"}, {"y", "0"}});
        element("a:ext", {{"cx", size(image.width)}, {"cy", size(image.height)}});
        out_.end();
        open("a:prstGeom", {{"prst", "rect"}});
        element("a:avLst", {});
        for (int i = 0; i < 5; ++i) // up to the graphic
            out_.end();
    }

    PartWriting& part_;
    XmlWriter& out_;
};

// Puts what has changed into the kept drawing. False if it has no place for that.
bool patch(const Image& image, const Image& old, const XmlElement& drawing, const PictureParts& parts) {
    const XmlElement shape = parts.picture.child(pictureUri, "spPr");
    const XmlElement frame = shape ? shape.child(drawingUri, "xfrm") : XmlElement();
    if (image.width != old.width || image.height != old.height) {
        const auto setSize = [&](const XmlElement& extent) {
            if (!extent)
                return;
            extent.setAttribute("cx", std::to_string(image.width));
            extent.setAttribute("cy", std::to_string(image.height));
        };
        const XmlElement extent = parts.place.child(placeUri, "extent");
        if (!extent)
            return false;
        setSize(extent);
        setSize(frame ? frame.child(drawingUri, "ext") : XmlElement());
        for (const XmlElement& each : childrenOf(parts.place)) // a size as a part of the page beats it
            if (each.localName() == "sizeRelH" || each.localName() == "sizeRelV")
                parts.place.remove(each);
    }
    if (image.altText != old.altText) {
        const XmlElement about = parts.place.child(placeUri, "docPr");
        if (!about)
            return false;
        about.setAttribute("descr", toUtf8(image.altText));
    }
    if (image.crop != old.crop) {
        const XmlElement crop = parts.fill.child(drawingUri, "srcRect");
        if (!crop)
            return false;
        crop.setAttribute("l", std::to_string(image.crop.left));
        crop.setAttribute("t", std::to_string(image.crop.top));
        crop.setAttribute("r", std::to_string(image.crop.right));
        crop.setAttribute("b", std::to_string(image.crop.bottom));
    }
    return bool(drawing);
}

} // namespace

void writePicture(PartWriting& part, const Image& image) {
    DocxWriting& document = part.document;
    DrawingWriter writer(part);
    const auto xml = image.original
                         ? XmlDocument::parseFragment(image.original->xml, image.original->namespaces,
                                                      Limits(), document.cancel)
                         : Result<XmlDocument>(cancelledError());
    document.checkStop();
    const PictureParts parts = xml ? pictureIn(xml.value().root()) : PictureParts();
    const auto embedded =
        parts.blip ? parts.blip.attribute(relationshipUri, "embed") : std::optional<std::string_view>();
    if (!parts.blip || (!embedded && !image.blob.bytes().empty())) {
        if (image.original || image.blob.bytes().empty())
            document.add(LossSeverity::Lost, LossCode::MissingTarget, "w:drawing");
        writer.write(image, {}, document.mediaOf(image.blob, {}));
        return;
    }

    // The bytes of now, which are most often those of the file.
    std::vector<RelationshipRef> relationships = image.original->relationships;
    const std::string id(embedded.value_or(""));
    for (RelationshipRef& each : relationships) {
        if (each.originalId != id || each.external || image.blob.bytes().empty())
            continue;
        const std::string old = each.target.empty() ? std::string() : each.target.substr(1);
        each.type = std::string(relationshipUri) + "/image";
        each.target = "/" + document.mediaOf(image.blob, old);
    }
    const XmlElement drawing = xml.value().root();
    const Image old = readPlacement(parts, document.props.scratch());
    part.repair(drawing, relationships);
    const bool isPatched = patch(image, old, drawing, parts);
    if (isPatched && image.layout == old.layout) {
        document.makeIdsUnique(drawing);
        part.out.raw(drawing.xml(), image.original->namespaces);
        return;
    }
    if (!isPatched)
        document.add(LossSeverity::Approximated, LossCode::UnsupportedValue, "w:drawing");
    const bool keepsGraphic = isPatched || image.crop == old.crop;
    writer.write(image, keepsGraphic ? parts.place.child(drawingUri, "graphic") : XmlElement(),
                 document.mediaOf(image.blob, {}));
}

} // namespace de
