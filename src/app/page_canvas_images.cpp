// The part of PageCanvas that brings pictures into the document: from files, from the clipboard and by
// dragging files.
#include "app/file_tools.h"
#include "app/new_images.h"
#include "app/page_canvas.h"
#include "app/selection_ends.h"
#include "core/base/document_limits.h"
#include "core/commands/images.h"
#include "platform/image_decoder.h"

#include <QClipboard>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QScopeGuard>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <optional>
#include <stop_token>
#include <utility>

namespace de {

// The width of the text there, and the height of that of the page.
ImageRoom PageCanvas::roomAt(const Position& position) {
    session_.layout().ensureLaidOut(position);
    const LayoutState& state = session_.layout().state();
    if (state.pages.empty()) // layout has failed
        return {fromPoints(400), fromPoints(600)};
    for (const Ref<PageLayout>& page : state.pages)
        for (const PlacedFragment& placed : page->items) {
            if (placed.fragment->block != position.block)
                continue;
            // A header that is too high would be cut off.
            ImageRoom room{placed.width,
                           placed.region == RegionKind::Body ? page->body.rect.height : page->height / 5};
            if (const Ref<ParagraphProps>& props = placed.fragment->props) {
                room.width -= props->indentStart.value_or(0) + props->indentEnd.value_or(0);
                if (position.offset == 0)
                    room.width -= std::max<Emu>(props->indentFirstLine.value_or(0), 0);
            }
            constexpr Emu least = 10 * emuPerPoint; // however narrow the place is
            return {std::max(room.width, least), std::max(room.height, least)};
        }
    const Region& body = state.pages.front()->body;
    return {body.rect.width, body.rect.height};
}

Selection PageCanvas::insertAt(const Selection& place, const std::vector<Image>& images, bool withCaret) {
    Selection behind = place;
    run(
        [&](const EditContext& now) -> Result<Transaction> {
            Result<Transaction> made = insertAll({now.document, place, now.tracking, now.author, now.clock,
                                                  now.ids, now.typingProps, now.wallClock},
                                                 images);
            if (made.ok()) {
                behind = made.value().selectionAfter.value_or(place);
                if (!withCaret)
                    made.value().selectionAfter.reset();
            }
            return made;
        },
        withCaret ? Affinity::After : caret().affinity);
    return behind;
}

void PageCanvas::insertImages(const QStringList& files) {
    endComposition();
    expect([files](const std::stop_token& stop) { return readImages(files, true, stop); },
           session_.editor().selection());
}

// ---- What takes time ----

void PageCanvas::expect(LoadImages load, const Selection& place) {
    arrivals_.push_back({std::move(load), place, session_.editor().selection()});
    loadNext();
    Q_EMIT message(tr("Pictures are being inserted."));
}

// Reading a disk, or making a PNG of a large screenshot, takes longer than a person should wait for a key.
void PageCanvas::loadNext() {
    if (loader_.isRunning() || holds_ > 0 || arrivals_.empty())
        return;
    const auto loaded = std::make_shared<NewImages>();
    loader_.start([loaded, load = std::move(arrivals_.front().load)](
                      const std::stop_token& stop) { *loaded = load(stop); },
                  [this, loaded] {
                      ready_ = std::move(*loaded);
                      insertReady();
                  });
}

void PageCanvas::insertReady() {
    if (holds_ > 0)
        return;
    if (std::optional<NewImages> ready = std::exchange(ready_, {}))
        insertArrival(*std::move(ready));
    loadNext();
}

void PageCanvas::holdPictures(const std::function<void()>& action) {
    ++holds_;
    // Also if the action throws. Not at once, as inserting could throw as well.
    const auto release = qScopeGuard([this] {
        --holds_;
        if (!arrivals_.empty() && !loader_.isRunning()) // else the loader calls it, or there is nothing
            QTimer::singleShot(0, this, &PageCanvas::insertReady);
    });
    action();
}

void PageCanvas::insertArrival(NewImages loaded) {
    endComposition(); // first, as it changes the document and so the place
    const Arrival arrival = std::move(arrivals_.front());
    arrivals_.erase(arrivals_.begin());
    if (!loaded.images.empty()) {
        const ImageRoom room = roomAt(
            endsOf(*leavesAround(session_.layout().state(), arrival.place.head.block), arrival.place).first);
        for (Image& image : loaded.images)
            fitInto(image, room);
        // Those that were asked for right after it, and so in the same place, go behind it.
        const auto sameAs = [&](Selection Arrival::* what) {
            std::vector<bool> result;
            result.reserve(arrivals_.size());
            for (const Arrival& each : arrivals_)
                result.push_back(each.*what == arrival.*what);
            return result;
        };
        const std::vector<bool> samePlace = sameAs(&Arrival::place), sameUser = sameAs(&Arrival::selection);
        const bool withCaret = arrival.selection == session_.editor().selection();
        const Selection behind = insertAt(arrival.place, loaded.images, withCaret);
        for (std::size_t i = 0; i < arrivals_.size(); ++i) {
            if (samePlace[i])
                arrivals_[i].place = behind;
            if (sameUser[i] && withCaret)
                arrivals_[i].selection = behind;
        }
    } else if (loaded.refused.isEmpty()) {
        Q_EMIT message(tr("Nothing was inserted: out of memory."));
    }
    if (!loaded.refused.isEmpty())
        refuse(loaded.refused, !loaded.images.empty());
}

// Text that has come to the place meanwhile stays, behind the pictures.
void PageCanvas::moveArrivals(const Change& change) {
    if (arrivals_.empty())
        return;
    const auto move = [&](Selection& place) {
        const Selection moved{change.mapping.map(place.anchor, Gravity::Before).pos,
                              change.mapping.map(place.head, Gravity::Before).pos};
        const Position start = endsOf(leavesAround(change.after, moved.head.block), moved).first;
        place = start.block != BlockId{} ? Selection{start, start} : session_.editor().selection();
    };
    for (Arrival& each : arrivals_) {
        move(each.place);
        move(each.selection);
    }
}

void PageCanvas::refuse(const QStringList& names, bool hasOthers) {
    constexpr qsizetype most = 3;
    constexpr int mostLetters = 60;
    QStringList shown;
    for (const QString& name : names.first(std::min(names.size(), most)))
        shown += name.size() <= mostLetters ? name : name.left(mostLetters) + QChar(0x2026);
    QString list = shown.join(QStringLiteral(", "));
    if (names.size() > most)
        list = tr("%1 and %2 more").arg(list, QString::number(names.size() - most));
    const QString reason = tr("Only %1 pictures of at most %2 MB and %3 megapixels can be inserted.")
                               .arg(readableImageFormats().join(QStringLiteral(", ")))
                               .arg(mostImageBytes / (std::size_t{1024} * 1024))
                               .arg(DocumentLimits().imagePixels / 1'000'000);
    Q_EMIT message(tr("Not inserted: %1. %2 %3")
                       .arg(list, reason,
                            hasOthers ? tr("The other pictures are in the document.")
                                      : tr("The document is as it was.")));
}

// ---- The clipboard ----

bool PageCanvas::pastePicture() {
    const QMimeData* offered = QGuiApplication::clipboard()->mimeData();
    if (!offered)
        return false;
    // Before the text, which for files of Finder is their names.
    if (const QStringList files = localFiles(*offered); !files.isEmpty()) {
        endComposition();
        expect([files](const std::stop_token& stop) { return readImages(files, false, stop); },
               session_.editor().selection());
        return true;
    }
    if (offered->hasFormat(QStringLiteral("text/plain")))
        return false;
    if (!hasPicture(*offered))
        return false;
    endComposition();
    const Selection place = session_.editor().selection();
    const QString name = tr("the picture on the clipboard");
    if (std::optional<std::vector<std::byte>> bytes = copiedBytes(*offered)) {
        expect([bytes = *std::move(bytes),
                name](const std::stop_token&) mutable { return imageFrom(std::move(bytes), name); },
               place);
        return true;
    }
    const auto image = offered->imageData().value<QImage>();
    if (image.isNull() ||
        static_cast<std::uint64_t>(image.width()) * static_cast<std::uint64_t>(image.height()) >
            DocumentLimits().imagePixels) {
        refuse({name}, false);
        return true;
    }
    expect([image, name](const std::stop_token& stop) { return imageFrom(toPng(image, stop), name); }, place);
    return true;
}

// ---- Dragging files ----

void PageCanvas::dragEnterEvent(QDragEnterEvent* event) { dragMoveEvent(event); }

void PageCanvas::dragMoveEvent(QDragMoveEvent* event) {
    event->ignore();
    if (localFiles(*event->mimeData()).isEmpty() || !event->possibleActions().testFlag(Qt::CopyAction))
        return;
    event->setDropAction(Qt::CopyAction); // never move: the file stays where it is
    event->accept();
    showDropCaret(documentsIn(*event->mimeData()).isEmpty() ? caretAt(event->position()) : std::nullopt);
}

void PageCanvas::dragLeaveEvent(QDragLeaveEvent* /*event*/) { showDropCaret({}); }

void PageCanvas::dropEvent(QDropEvent* event) {
    showDropCaret({});
    event->ignore();
    const QStringList files = localFiles(*event->mimeData());
    if (files.isEmpty())
        return;
    // Documents open, whatever else comes with them.
    if (const QStringList documents = documentsIn(*event->mimeData()); !documents.isEmpty()) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        Q_EMIT documentsDropped(documents);
        return;
    }
    endComposition();
    const std::optional<Caret> place = caretAt(event->position());
    if (!place)
        return;
    event->setDropAction(Qt::CopyAction);
    event->accept();
    expect([files](const std::stop_token& stop) { return readImages(files, false, stop); },
           {place->position, place->position});
}

void PageCanvas::showDropCaret(const std::optional<Caret>& caret) {
    dropAt_ = caret;
    measure();
}

} // namespace de
