#include "io/pdf/pdf_exporter.h"

#include "platform/image_decoder.h"
#include "platform/image_parts.h"
#include "platform/image_source.h"
#include "platform/page_painter.h"

#include <QIODevice>
#include <QImage>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSize>
#include <QSizeF>
#include <QString>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <variant>

namespace de {

namespace {

// A pixel is the thinnest line, and no picture has more of them. Text is not rounded to pixels.
constexpr int dotsPerInch = 300;

// Passes on what Qt writes, until something fails.
class SinkDevice : public QIODevice {
public:
    explicit SinkDevice(ByteSink& sink) : sink_(sink) { open(QIODevice::WriteOnly | QIODevice::Unbuffered); }
    bool isSequential() const override { return true; }

    std::optional<Error> failure; // from then on the sink gets nothing more

protected:
    qint64 readData(char* /*to*/, qint64 /*most*/) override { return -1; }
    qint64 writeData(const char* from, qint64 length) override {
        if (failure)
            return -1;
        try { // no exception may go through Qt
            const Result<void> done =
                sink_.write(std::as_bytes(std::span(from, static_cast<std::size_t>(length))));
            if (!done.ok())
                failure = done.error();
        } catch (const std::bad_alloc&) {
            failure = Error{ErrorCode::OutOfMemory, "out of memory", {}};
        }
        return failure ? -1 : length;
    }

private:
    ByteSink& sink_;
};

// Decodes at once. Qt writes the very same QImage only once, so those of earlier pages are kept.
class PrintedImages : public ImageSource {
public:
    PrintedImages(QPainter& painter, const CancelToken& cancel) : painter_(painter), cancel_(cancel) {}

    Answer find(const Image& image, QSize pixels) override {
        // Qt packs a picture as a JPEG, or without loss. The painter keeps the hint until this one is drawn.
        const bool isPhoto = hasAt(image.blob.bytes(), 0, "\xFF\xD8\xFF");
        painter_.setRenderHint(QPainter::LosslessImageRendering, !isPhoto);

        // Qt cuts a picture between its pixels only, so one with a crop gets just those of its place.
        // shortcut: of one that is cropped to a tiny part, an edge can be off by half a pixel of its own.
        constexpr std::int64_t most = 40'000'000;
        const bool isExact = image.crop != Crop() && std::int64_t{pixels.width()} * pixels.height() <= most;
        if (!isExact && image.pixelWidth > 0 && image.pixelHeight > 0) {
            const auto bounded = [](int count, std::uint32_t own) {
                return static_cast<int>(std::min(static_cast<std::uint32_t>(count), own));
            };
            pixels = {bounded(pixels.width(), image.pixelWidth), bounded(pixels.height(), image.pixelHeight)};
        }

        const auto [first, last] = kept_.equal_range(image.blob.hash());
        const auto found = std::find_if(first, last, [&](const auto& each) {
            const Kept& kept = each.second;
            return kept.pixels == pixels && kept.isExact == isExact && kept.blob == image.blob;
        });
        if (found != last)
            return {found->second.image, found->second.image.isNull()};

        QImage made = decodeImage(image.blob.bytes(), pixels, cancel_);
        if (isExact && !made.isNull() && made.size() != pixels)
            made = made.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        constexpr qsizetype mostBytes = 268'435'456;
        if (bytes_ + made.sizeInBytes() > mostBytes) {
            kept_.clear();
            bytes_ = 0;
        }
        bytes_ += made.sizeInBytes();
        kept_.emplace(image.blob.hash(), Kept{image.blob, pixels, isExact, made});
        if (made.isNull())
            damaged_.insert(image.blob.hash());
        return {made, made.isNull()};
    }

    bool isDamaged(const Image& image) const { return damaged_.contains(image.blob.hash()); }

private:
    struct Kept {
        Blob blob;
        QSize pixels;
        bool isExact = false;
        QImage image; // null: it cannot be read
    };
    QPainter& painter_;
    const CancelToken& cancel_;
    std::multimap<std::size_t, Kept> kept_; // by the hash of the bytes
    std::set<std::size_t> damaged_;
    qsizetype bytes_ = 0;
};

// Reports what pages do not show, each thing once, also if several pages have it.
class Losses {
public:
    void addFrom(const PageLayout& page, const PrintedImages& images) {
        for (const PlacedFragment& placed : page.items)
            for (const PlacedLine& line : placed.fragment->lines)
                for (const LinePart& part : line.line->parts)
                    if (part.kind == LinePart::Kind::Object &&
                        seen_.emplace(placed.fragment->block, part.begin).second)
                        add(*placed.fragment, part, images);
    }
    LossReport take() { return std::move(report_); }

private:
    void add(const Fragment& fragment, const LinePart& part, const PrintedImages& images) {
        if (!fragment.content) {
            report_.add(LossSeverity::Lost, LossCode::UnknownElement, part.shown,
                        Position{fragment.block, 0});
            return;
        }
        const InlineContent& content = *fragment.content;
        const auto item = std::ranges::lower_bound(content.items, part.begin, {}, &InlineItem::offset);
        const Position at{fragment.block, content.map.toModel(part.begin, Side::After)};
        if (const auto* image = std::get_if<Ref<Image>>(&item->object)) {
            if (images.isDamaged(**image))
                report_.add(LossSeverity::Lost, LossCode::UnreadablePicture, {}, at);
        } else if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&item->object)) {
            report_.add(LossSeverity::Lost, LossCode::UnknownElement, (*opaque)->xml->label, at);
        } else if (item->kind == InlineItem::Kind::Note) {
            report_.add(LossSeverity::Lost, LossCode::Footnote, {}, at);
        }
    }

    std::set<std::pair<BlockId, std::uint32_t>> seen_;
    LossReport report_;
};

QPageLayout paperOf(const PageLayout& page) {
    const QSizeF size(toPoints(page.width), toPoints(page.height));
    return {QPageSize(size, QPageSize::Point, {}, QPageSize::ExactMatch), QPageLayout::Portrait, QMarginsF()};
}

Error failed(ErrorCode code, const char* message) { return {code, message, "write a PDF"}; }

Result<LossReport> writePages(const LayoutState& layout, const std::u16string& title, ByteSink& sink,
                              const CancelToken& cancel) {
    SinkDevice device(sink);
    QPdfWriter writer(&device);
    writer.setResolution(dotsPerInch);
    writer.setTitle(QString::fromStdU16String(title));
    writer.setPageLayout(paperOf(*layout.pages.front()));

    QPainter painter;
    const bool hasBegun = painter.begin(&writer);
    if (device.failure)
        return *device.failure;
    if (!hasBegun)
        return failed(ErrorCode::InvalidArgument, "Qt cannot write the file");
    constexpr double scale = dotsPerInch / 72.0;
    painter.scale(scale, scale);

    PrintedImages images(painter, cancel);
    PagePainter pages;
    Losses losses;
    for (std::size_t i = 0; i < layout.pages.size() && !device.failure; ++i) {
        const PageLayout& page = *layout.pages[i];
        if (i > 0) {
            writer.setPageLayout(paperOf(page));
            writer.newPage();
        }
        PaintOptions options;
        options.images = &images;
        pages.paint(painter, page, options);
        losses.addFrom(page, images);
        if (cancel.stop_requested() && !device.failure)
            device.failure = cancelledError();
    }
    painter.end(); // writes the fonts and the table of contents, or nothing after a failure
    if (device.failure)
        return *device.failure;
    return losses.take();
}

} // namespace

PdfExporter::PdfExporter(LayoutState layout) : layout_(std::move(layout)) {}

Result<LossReport> PdfExporter::write(const Document& document, const ExportContext& context, ByteSink& sink,
                                      const CancelToken& cancel) {
    if (cancel.stop_requested())
        return cancelledError();
    try {
        if (!layout_.isComplete() || !(layout_.document == document))
            return failed(ErrorCode::InvalidArgument, "the layout is not a complete one of this document");
        return writePages(layout_, context.title, sink, cancel);
    } catch (const std::bad_alloc&) {
        return failed(ErrorCode::OutOfMemory, "out of memory");
    }
}

} // namespace de
