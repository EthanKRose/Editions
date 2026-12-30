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
#include <vector>

namespace de {

namespace {

// Writes a drawing with DrawingML, whose attributes are in no namespace.
class DrawingWriter {
public:
    explicit DrawingWriter(PartWriting& part) : part_(part), out_(part.out) {}

    // w:drawing with what the model has, all of it new.
    void write(const Image& image, const std::string& media) {
        out_.start("w:drawing");
        startPlace(image);
        writeContent(image, media, {});
        out_.end();
        out_.end();
    }

    // The same around what the file had: the elements in `place`, where `old` was read from, stay unless the
    // model has another value for them. So do its attributes if it stays an anchor. Without the kept picture
    // that is written anew. The elements must not be used afterwards.
    void write(const Image& image, const std::string& media, const XmlElement& drawing,
               const XmlElement& place, const Image& old, bool keepsGraphic) {
        const bool staysAnchor = image.layout && old.layout;
        const bool isMoved = staysAnchor && (image.layout->horizontal != old.layout->horizontal ||
                                             image.layout->vertical != old.layout->vertical);
        const bool isSimple = flagOf(place.attribute("", "simplePos").value_or("0")).value_or(false);
        if (staysAnchor)
            patchAnchor(*image.layout, *old.layout, place);

        std::vector<Piece> pieces;
        for (const XmlElement& child : childrenOf(place)) {
            const std::string slot = slotOf(child);
            const bool isKept = slot == "graphic"     ? keepsGraphic
                                : slot == "positionH" ? staysAnchor && !(isMoved && isSimple) &&
                                                            image.layout->horizontal == old.layout->horizontal
                                : slot == "positionV" ? staysAnchor && !(isMoved && isSimple) &&
                                                            image.layout->vertical == old.layout->vertical
                                : slot == wrapSlot    ? staysAnchor && image.layout->wrap == old.layout->wrap
                                : isOfBothPlaces(slot) ? true
                                                       : staysAnchor;
            if (isKept)
                pieces.push_back({slot, child.xml(), child.namespaces()});
        }

        const std::vector<NamespaceBinding> namespaces = drawing.namespaces();
        // Our own elements go into the kept one, so our prefixes must mean the same there.
        const auto isOurs = [&](const NamespaceBinding& own) {
            const auto& ours = part_.document.namespaces();
            const auto same = std::ranges::find(ours, own.prefix, &NamespaceBinding::prefix);
            return same == ours.end() || same->uri == own.uri;
        };
        const bool keepsPlace = staysAnchor && std::ranges::all_of(place.namespaces(), isOurs);
        std::string tail;
        if (keepsPlace) {
            place.setText("|");
            const std::string xml = drawing.xml();
            const std::size_t at = xml.rfind(">|</") + 1;
            tail = xml.substr(at + 1);
            out_.openRaw(std::string_view(xml).substr(0, at), namespaces);
        } else {
            out_.start("w:drawing");
            startPlace(image);
        }
        writeContent(image, media, pieces);
        if (keepsPlace) {
            out_.closeRaw(tail);
        } else {
            out_.end();
            out_.end();
        }
    }

private:
    using Attributes = std::initializer_list<std::pair<std::string_view, std::string>>;

    // A kept child of wp:inline or wp:anchor.
    struct Piece {
        std::string slot, xml;
        std::vector<NamespaceBinding> namespaces;
    };
    static constexpr std::string_view wrapSlot = "wrap";

    // Where the child belongs: the name that the schema has for it, also if it is there in more than one form
    // for older programs, and one name for each kind of wrapping.
    static std::string slotOf(const XmlElement& child) {
        for (const XmlElement& each : alternativeOf(child))
            if (each.is(placeUri, "positionH") || each.is(placeUri, "positionV"))
                return std::string(each.localName());
        if (child.is(drawingUri, "graphic"))
            return "graphic";
        if (child.namespaceUri() != placeUri)
            return {};
        return std::string(child.localName().starts_with(wrapSlot) ? wrapSlot : child.localName());
    }
    static bool isOfBothPlaces(std::string_view slot) {
        return slot == "extent" || slot == "effectExtent" || slot == "docPr" || slot == "cNvGraphicFramePr";
    }

    // Attributes that have another value now, and the side of the text in the kept wrapping.
    static void patchAnchor(const FloatLayout& now, const FloatLayout& old, const XmlElement& place) {
        const auto set = [&place](std::string_view name, auto value, auto before) {
            if (value != before)
                place.setAttribute(name, std::to_string(+value));
        };
        set("distT", now.distanceTop, old.distanceTop);
        set("distB", now.distanceBottom, old.distanceBottom);
        set("distL", now.distanceLeft, old.distanceLeft);
        set("distR", now.distanceRight, old.distanceRight);
        set("relativeHeight", now.stackOrder, old.stackOrder);
        set("locked", now.lockAnchor, old.lockAnchor);
        set("layoutInCell", now.layoutInCell, old.layoutInCell);
        set("allowOverlap", now.allowOverlap, old.allowOverlap);
        if (now.wrap != old.wrap)
            place.setAttribute("behindDoc", now.wrap == WrapMode::Behind ? "1" : "0");
        if (now.horizontal != old.horizontal || now.vertical != old.vertical)
            place.setAttribute("simplePos", "0");
        if (now.side == old.side)
            return;
        for (const XmlElement& child : childrenOf(place))
            if (child.is(placeUri, "wrapSquare") || child.is(placeUri, "wrapTight") ||
                child.is(placeUri, "wrapThrough"))
                child.setAttribute("wrapText", nameOf(now.side, sideNames));
    }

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

    void startPlace(const Image& image) {
        if (!image.layout) {
            open("wp:inline", {{"distT", "0"}, {"distB", "0"}, {"distL", "0"}, {"distR", "0"}});
            return;
        }
        const FloatLayout& layout = *image.layout;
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
    }

    // All in wp:inline or wp:anchor, in the order of the schema: the kept piece, or else what the model has.
    void writeContent(const Image& image, const std::string& media, std::vector<Piece> pieces) {
        const auto isWritten = [&](std::string_view slot) {
            const auto piece = std::ranges::find(pieces, slot, &Piece::slot);
            if (piece == pieces.end())
                return false;
            out_.raw(piece->xml, piece->namespaces);
            pieces.erase(piece);
            return true;
        };
        if (image.layout) {
            if (!isWritten("simplePos"))
                element("wp:simplePos", {{"x", "0"}, {"y", "0"}});
            if (!isWritten("positionH"))
                writePosition("wp:positionH", image.layout->horizontal, true);
            if (!isWritten("positionV"))
                writePosition("wp:positionV", image.layout->vertical, false);
        }
        if (!isWritten("extent"))
            element("wp:extent", {{"cx", size(image.width)}, {"cy", size(image.height)}});
        isWritten("effectExtent");
        if (image.layout && !isWritten(wrapSlot))
            writeWrap(*image.layout);
        const std::string id = part_.document.newDrawingId();
        if (!isWritten("docPr"))
            element("wp:docPr", {{"id", id}, {"name", "Picture " + id}, {"descr", toUtf8(image.altText)}});
        isWritten("cNvGraphicFramePr");
        if (!isWritten("graphic"))
            writeGraphic(image, id, media);
        for (const Piece& piece : pieces) // such as a size as a part of the page
            out_.raw(piece.xml, piece.namespaces);
    }

    void writeWrap(const FloatLayout& layout) {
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

// Puts what has changed into the kept drawing, but not the layout. False if it has no place for something.
bool patch(const Image& image, const Image& old, const PictureParts& parts) {
    bool isWhole = true;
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
        isWhole = bool(extent);
        setSize(extent);
        setSize(frame ? frame.child(drawingUri, "ext") : XmlElement());
        for (const XmlElement& each : childrenOf(parts.place)) // a size as a part of the page beats it
            if (each.localName() == "sizeRelH" || each.localName() == "sizeRelV")
                parts.place.remove(each);
    }
    if (image.altText != old.altText) {
        if (const XmlElement about = parts.place.child(placeUri, "docPr"))
            about.setAttribute("descr", toUtf8(image.altText));
        else
            isWhole = false;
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
    return isWhole;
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
        writer.write(image, document.mediaOf(image.blob, {}));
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
    const bool isPatched = patch(image, old, parts);
    document.makeIdsUnique(drawing);
    if (isPatched && image.layout == old.layout) {
        part.out.raw(drawing.xml(), image.original->namespaces);
        return;
    }
    if (!isPatched)
        document.add(LossSeverity::Approximated, LossCode::UnsupportedValue, "w:drawing");
    writer.write(image, document.mediaOf(image.blob, {}), drawing, parts.place, old,
                 isPatched || image.crop == old.crop);
}

} // namespace de
