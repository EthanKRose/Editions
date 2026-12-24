// The part of PageCanvas that brings pictures into the document: from files, from the clipboard and by
// dragging files.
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
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>

#include <algorithm>
#include <memory>
#include <span>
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
            ImageRoom room{placed.width, page->body.rect.height};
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

Selection PageCanvas::insertAt(const Selection& place, const std::vector<Image>& images) {
    Editor& editor = session_.editor();
    const bool isHere = place == editor.selection();
    Selection behind = place;
    run(
        [&](const EditContext& now) -> Result<Transaction> {
            Result<Transaction> made = insertAll({now.document, place, now.tracking, now.author, now.clock,
                                                  now.ids, now.typingProps, now.wallClock},
                                                 images);
            if (made.ok()) {
                behind = made.value().selectionAfter.value_or(place);
                if (!isHere) // the user has gone on: that stays where it is
                    made.value().selectionAfter.reset();
            }
            return made;
        },
        isHere ? Affinity::After : caret().affinity);
    return behind;
}

void PageCanvas::insertImages(const QStringList& files) {
    endComposition();
    insertFiles(files, session_.editor().selection());
}

void PageCanvas::insertFiles(const QStringList& files, const Selection& place) {
    // So that very many photos at once cannot take all the memory. As much as a document may have.
    std::size_t left = std::size_t{1024} * 1024 * 1024;
    const ImageRoom room = roomAt(endsOf(*session_.layout().state().leaves, place).first);
    std::vector<Image> images;
    QStringList refused;
    for (const QString& path : files) {
        Result<std::vector<std::byte>> bytes = readImageFile(path);
        const std::size_t size = bytes.ok() ? bytes.value().size() : 0;
        const Result<Image> made =
            bytes.ok() && size <= left ? newImage(std::move(bytes).value(), room) : Result<Image>(Error{});
        if (made.ok()) {
            images.push_back(made.value());
            left -= size;
        } else {
            refused += QFileInfo(path).fileName().simplified();
        }
    }
    if (!images.empty()) {
        if (place != session_.editor().selection())
            select(place.anchor, {place.head, Affinity::After}, false);
        insertAt(place, images);
    }
    if (!refused.isEmpty())
        refuse(refused, !images.empty());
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
        insertImages(files);
        return true;
    }
    if (offered->hasFormat(QStringLiteral("text/plain")))
        return false;
    endComposition();
    const Selection place = session_.editor().selection();
    if (hasPicture(*offered)) {
        const QString name = tr("the picture on the clipboard");
        if (std::optional<std::vector<std::byte>> bytes = copiedBytes(*offered)) {
            const Result<Image> made =
                newImage(*std::move(bytes), roomAt(endsOf(*session_.layout().state().leaves, place).first));
            if (made.ok())
                insertAt(place, {made.value()});
            else
                refuse({name}, false);
            return true;
        }
        const auto image = offered->imageData().value<QImage>();
        if (image.isNull() ||
            static_cast<std::uint64_t>(image.width()) * static_cast<std::uint64_t>(image.height()) >
                DocumentLimits().imagePixels) {
            refuse({name}, false);
            return true;
        }
        pastes_.push_back({image, place});
        packNextPaste();
        Q_EMIT message(tr("The picture is being pasted."));
        return true;
    }
    return false;
}

// Making a PNG of a large screenshot takes longer than a person should wait for the next key.
void PageCanvas::packNextPaste() {
    if (encoder_.isRunning() || pastes_.empty())
        return;
    const auto bytes = std::make_shared<std::vector<std::byte>>();
    encoder_.start(
        [bytes, image = pastes_.front().image](const std::stop_token& stop) { *bytes = toPng(image, stop); },
        [this, bytes] {
            insertPaste(std::move(*bytes));
            packNextPaste();
        });
}

void PageCanvas::insertPaste(std::vector<std::byte> bytes) {
    endComposition(); // first, as it changes the document and so the place
    const Selection place = pastes_.front().place;
    pastes_.erase(pastes_.begin());
    const Result<Image> made =
        newImage(std::move(bytes), roomAt(endsOf(*session_.layout().state().leaves, place).first));
    if (!made.ok()) {
        refuse({tr("the picture on the clipboard")}, false);
        return;
    }
    // One that was pasted right after it, and so in the same place, goes behind it.
    std::vector<bool> follow;
    follow.reserve(pastes_.size());
    for (const PendingPaste& each : pastes_)
        follow.push_back(each.place == place);
    const Selection behind = insertAt(place, {made.value()});
    for (std::size_t i = 0; i < pastes_.size(); ++i)
        if (follow[i])
            pastes_[i].place = behind;
}

// Text that has come to the place meanwhile stays, behind the picture.
void PageCanvas::movePastes(const Change& change) {
    for (PendingPaste& each : pastes_) {
        const Selection moved{change.mapping.map(each.place.anchor, Gravity::Before).pos,
                              change.mapping.map(each.place.head, Gravity::Before).pos};
        const Position start = endsOf(Leaves(change.after), moved).first;
        const bool isThere = start.block != BlockId{};
        each.place = isThere ? Selection{start, start} : session_.editor().selection();
    }
}

// ---- Dragging files ----

void PageCanvas::dragEnterEvent(QDragEnterEvent* event) { dragMoveEvent(event); }

void PageCanvas::dragMoveEvent(QDragMoveEvent* event) {
    event->ignore();
    if (localFiles(*event->mimeData()).isEmpty() || !event->possibleActions().testFlag(Qt::CopyAction))
        return;
    event->setDropAction(Qt::CopyAction); // never move: the file stays where it is
    event->accept();
    showDropCaret(caretAt(event->position()));
}

void PageCanvas::dragLeaveEvent(QDragLeaveEvent* /*event*/) { showDropCaret({}); }

void PageCanvas::dropEvent(QDropEvent* event) {
    showDropCaret({});
    event->ignore();
    const QStringList files = localFiles(*event->mimeData());
    if (files.isEmpty())
        return;
    endComposition();
    const std::optional<Caret> place = caretAt(event->position());
    if (!place)
        return;
    event->setDropAction(Qt::CopyAction);
    event->accept();
    insertFiles(files, {place->position, place->position});
}

void PageCanvas::showDropCaret(const std::optional<Caret>& caret) {
    dropAt_ = caret;
    measure();
}

} // namespace de
